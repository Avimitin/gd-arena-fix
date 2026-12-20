#include "model.h"
#include "../model_assets.h"
#include <shellapi.h>
#include <tlhelp32.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <cwctype>
#include <memory>
#include <set>
#include <stdexcept>

#define WHEN(c, ...) ((void)((c) && ((__VA_ARGS__), 1)))
#define FN(sig, ...)                                                                                                   \
    sig {                                                                                                              \
        __VA_ARGS__;                                                                                                   \
    }

namespace editor {
namespace {
struct Handle {
    HANDLE v = INVALID_HANDLE_VALUE;
    FN(~Handle(), WHEN(v != INVALID_HANDLE_VALUE, CloseHandle(v)))
};
struct RegKey {
    HKEY h = nullptr;
    FN(~RegKey(), WHEN(h, RegCloseKey(h)))
};
FN(void fail(const char* op),
   throw std::runtime_error(std::string(op) + " (Windows error " + std::to_string(GetLastError()) + ")"))
FN(std::wstring decode(const unsigned char* d, size_t n, UINT cp, DWORD fl = 0), if (!n) return {};
   const int cnt = MultiByteToWideChar(cp, fl, reinterpret_cast<const char*>(d), int(n), nullptr, 0);
   WHEN(!cnt, fail("Cannot decode configuration")); std::wstring res(cnt, 0);
   MultiByteToWideChar(cp, fl, reinterpret_cast<const char*>(d), int(n), res.data(), cnt); return res)
FN(std::vector<unsigned char> utf16(const std::wstring& s),
   std::vector<unsigned char> res(2 + s.size() * sizeof(wchar_t), 0xff);
   res[1] = 0xfe; memcpy(res.data() + 2, s.data(), s.size() * sizeof(wchar_t)); return res)
FN(
    void atomic_save(const Path& path, const Snapshot& exp, const std::vector<unsigned char>& bytes),
    if (!(read_file(path) == exp)) throw std::runtime_error("The file changed on disk. Reload before saving.");
    if (exp.exists && exp.bytes == bytes) return; static std::atomic<unsigned> serial{}; SYSTEMTIME t{};
    GetLocalTime(&t); wchar_t stamp[128]{};
    swprintf_s(stamp, L"%04u%02u%02u-%02u%02u%02u-%03u-%lu-%u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute,
               t.wSecond, t.wMilliseconds, GetCurrentProcessId(), ++serial);
    Path tmp = path; tmp += std::wstring(L".tmp-") + stamp; try {
        {
            Handle f{CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr)};
            DWORD wr = 0;
            WHEN(f.v == INVALID_HANDLE_VALUE, fail("Cannot create temporary configuration"));
            WHEN(!WriteFile(f.v, bytes.data(), DWORD(bytes.size()), &wr, nullptr) || wr != bytes.size(),
                 fail("Cannot write configuration"));
            WHEN(!FlushFileBuffers(f.v), fail("Cannot flush configuration"));
        }
        if (!(read_file(path) == exp))
            throw std::runtime_error("The file changed during Save. Reload before saving.");
        WHEN(!(exp.exists ? ReplaceFileW(path.c_str(), tmp.c_str(), nullptr, 0, nullptr, nullptr)
                          : MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_WRITE_THROUGH)),
             fail(exp.exists ? "Cannot replace configuration" : "Cannot create configuration"));
    } catch (...) {
        DeleteFileW(tmp.c_str());
        throw;
    })
FN(bool valid_exe(const Path& exe),
   return !exe.empty() && exe.is_absolute() && exe.wstring().find_first_of(L"\"\r\n") == std::wstring::npos)
FN(std::string_view trim_sv(std::string_view v), const auto a = v.find_first_not_of(" \t\r");
   return a == v.npos ? std::string_view{} : v.substr(a, v.find_last_not_of(" \t\r") - a + 1))
FN(bool digits_sv(std::string_view v),
   return !v.empty() && v.size() <= 5 && v.find_first_not_of("0123456789") == v.npos)
FN(
    void record_flag(DiagnosticFacts& facts, std::string_view name, std::string_view val, std::string_view src = {}),
    WHEN(name.starts_with("sp2x-"), name.remove_prefix(5));
    name = name == "dxmainadapter" ? "monitor"
           : name == "9on12"       ? "dx9on12"
                                   : name;
    if (name == "k" || name == "z") {
        val = (val.size() >= 2 && val.front() == '"' && val.back() == '"') ? val.substr(1, val.size() - 2) : val;
        val.remove_prefix(val.find_last_of("/\\") + 1);
        if (lower(std::wstring(val.begin(), val.end())) != L"gd-arena-fix.dll")
            return;
        val = "gd-arena-fix.dll";
    } else if (name == "graphics-force-refresh" || name == "graphics-force-refresh-sub" || name == "gdalayout" ||
               name == "monitor" || name == "vsyncbuffer") {
        if (!digits_sv(val))
            return;
    } else if (name == "forceres" || name == "forceressub" || name == "changeres" || name == "wsize") {
        const auto c = val.find(',');
        if (c == val.npos || !digits_sv(val.substr(0, c)) || !digits_sv(val.substr(c + 1)))
            return;
    } else if (name == "mainmonitor") {
        if (!val.starts_with(R"(\\.\DISPLAY)") || !digits_sv(val.substr(11)))
            return;
    } else {
        static constexpr std::string_view sw[]{"w",
                                               "graphics-force-single-adapter",
                                               "gdaonewindow",
                                               "overlaydisable",
                                               "nod3d9devhook",
                                               "dx9on12",
                                               "nvprofile",
                                               "forceresswap",
                                               "cmdoverride",
                                               "gdnoframelimiter"};
        if (!val.empty() || std::find(std::begin(sw), std::end(sw), name) == std::end(sw))
            return;
    } const std::wstring fl(name.begin(), name.end()),
    st(val.begin(), val.end());
    src.empty() ? (void)facts.try_emplace(L"flag." + fl, st)
                : (void)(facts[L"flag." + fl] = st, facts[L"flagSource." + fl] = std::wstring(src.begin(), src.end())))
} // namespace

FN(std::wstring lower(std::wstring v),
   std::transform(v.begin(), v.end(), v.begin(), [](wchar_t c) { return wchar_t(towlower(c)); });
   return v)
FN(std::wstring trim(const std::wstring& v), const auto a = v.find_first_not_of(L" \t\r\n");
   return a == std::wstring::npos ? std::wstring{} : v.substr(a, v.find_last_not_of(L" \t\r\n") - a + 1))
FN(bool number(const std::wstring& text, long long lo, long long hi, long long& out),
   const bool neg = !text.empty() && text[0] == L'-', sgn = neg || (!text.empty() && text[0] == L'+');
   if (text.empty() || text.size() > (lo < 0 ? 11u : 10u) || (sgn && (lo >= 0 || text.size() == 1))) return false;
   unsigned long long n = 0;
   for (size_t i = sgn; i < text.size();
        ++i) if (text[i] < L'0' || text[i] > L'9' || (n = n * 10 + text[i] - L'0') > 4294967295ULL) return false;
   out = neg ? -static_cast<long long>(n) : static_cast<long long>(n); return out >= lo && out <= hi)
FN(bool selector_valid(const std::wstring& value), const auto s = lower(value);
   if (s == L"primary" || (s.starts_with(L"\\\\?\\") && s.size() > 4)) return true;
   constexpr std::wstring_view pfx = L"\\\\.\\display";
   const auto tail = s.starts_with(pfx) ? s.substr(pfx.size()) : std::wstring{};
   return !tail.empty() && tail != L"0" &&
          std::all_of(tail.begin(), tail.end(), [](wchar_t c) { return c >= L'0' && c <= L'9'; }))
FN(
    Snapshot read_file(const Path& path),
    Handle f{CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                         OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};
    if (f.v == INVALID_HANDLE_VALUE) {
        WHEN(GetLastError() != ERROR_FILE_NOT_FOUND && GetLastError() != ERROR_PATH_NOT_FOUND,
             fail("Cannot read configuration"));
        return {};
    } LARGE_INTEGER sz{};
    WHEN(!GetFileSizeEx(f.v, &sz), fail("Cannot read configuration size"));
    if (sz.QuadPart > 8 * 1024 * 1024) throw std::runtime_error("Configuration exceeds the 8 MiB editor limit.");
    Snapshot res{true, std::vector<unsigned char>(size_t(sz.QuadPart))}; DWORD got = 0;
    WHEN(!ReadFile(f.v, res.bytes.data(), DWORD(res.bytes.size()), &got, nullptr) || got != res.bytes.size(),
         fail("Cannot read complete configuration"));
    return res)

FN(
    Model Model::open(const Path& file), Model m; m.path = std::filesystem::absolute(file);
    m.loaded = read_file(m.path); const auto& b = m.loaded.bytes;
    if (b.size() >= 2 && ((b[0] == 0xff && b[1] == 0xfe) || (b[0] == 0xfe && b[1] == 0xff))) {
        if (b.size() % 2)
            throw std::runtime_error("Truncated UTF-16 configuration.");
        const bool le = b[0] == 0xff;
        for (size_t i = 2; i < b.size(); i += 2)
            m.text_ += wchar_t(le ? (b[i] | unsigned(b[i + 1]) << 8) : (unsigned(b[i]) << 8 | b[i + 1]));
        m.encoding_ = le ? Encoding::Utf16 : Encoding::Convert;
    } else if (b.size() >= 3 && b[0] == 0xef && b[1] == 0xbb && b[2] == 0xbf)
        m.text_ = decode(b.data() + 3, b.size() - 3, CP_UTF8, MB_ERR_INVALID_CHARS),
    m.encoding_ = Encoding::Convert;
    else if (std::any_of(b.begin(), b.end(), [](auto c) { return c >= 128; }) &&
             MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, reinterpret_cast<const char*>(b.data()), int(b.size()),
                                 nullptr, 0)) m.text_ = decode(b.data(), b.size(), CP_UTF8, MB_ERR_INVALID_CHARS),
    m.encoding_ = Encoding::Convert;
    else m.text_ = decode(b.data(), b.size(), CP_ACP);
    if (m.text_.find(L'\0') != std::wstring::npos) throw std::runtime_error("Configuration contains a NUL character.");
    m.encoding_warning = m.encoding_ == Encoding::Convert
                             ? L"Save will convert this file to UTF-16 LE for game compatibility."
                             : L"";
    m.parse(); WHEN(!m.loaded.exists, m.seed()); return m)

FN(
    void Model::parse(), auto add =
                             [&](const wchar_t* sec, const wchar_t* key, const wchar_t* fb) {
                                 Spec sp{sec, key, fb};
                                 const auto ord = fields.size();
                                 auto id = sp.id();
                                 WHEN(!loaded.exists, pending_.emplace(ord, id));
                                 fields.emplace(std::move(id), Field{std::move(sp), {}, {}, ord});
                                 section_ends_.try_emplace(sec, std::wstring::npos);
                             };
    for (std::wstring s : {L"Width=1920", L"Height=1080", L"Refresh=60", L"AnimationTiming=0", L"NoteSmoothing=1",
                           L"Diagnostics=0", L"DisableLive2D=1", L"DisableSideCompositing=1", L"KeyboardNavigation=0",
                           L"FastLogin=0", L"ExperimentalGuitar2P=0", L"HandSync=0", L"HandSyncMs=100", L"AutoPlay=0",
                           L"FastStartup=0"})
        add(L"display", s.substr(0, s.find(L'=')).c_str(), s.substr(s.find(L'=') + 1).c_str());
    add(L"launcher", L"AutoStartGame", L"0"); add(L"launcher", L"ExtraFlags", L"");
    add(L"backgrounds", L"SongSelect", L""); add(L"backgrounds", L"Gameplay", L"");
    for (auto k : gd::backgrounds::difficulty_keys) add(L"backgrounds", k, L"");
    add(L"backgrounds", L"ScoreResult", L""); for (auto k : gd::shutters::keys) add(L"shutters", k, L"");
    for (auto k : gd::notes::guitar_keys) add(L"notes", k, L"");
    for (auto k : gd::notes::drum_keys) add(L"notes", k, L"");
    for (auto k : gd::notes::hit_effect_keys) add(L"notes", k, L""); add(L"characters", L"AutoFit", L"1");
    for (std::wstring s : gd::characters::names) add(L"characters", s.c_str(), L""),
    add(L"characters", (s + L"Scale").c_str(), L"100"), add(L"characters", (s + L"X").c_str(), L"0"),
    add(L"characters", (s + L"Y").c_str(), L"0");
    for (auto b : gd::navigation::bindings) add(L"display", b.name, b.fallback); static constexpr const wchar_t* outs[]{
        L"Enabled", L"0", L"CustomRouting", L"1", L"ForceResultLive2D", L"0", L"MissingMonitor", L"disable"};
    for (size_t i = 0; i < std::size(outs); i += 2) add(L"outputs", outs[i], outs[i + 1]);
    static constexpr const wchar_t* rkeys[]{L"Enabled", L"0", L"Monitor", L"", L"Mode", L"borderless", L"Refresh", L"0",
                                            L"X", L"0", L"Y", L"0", L"Width", L"0", L"Height", L"0", L"Fit",
                                            L"contain"};
    for (std::wstring role : {L"main", L"left", L"right", L"touch"}) {
        const auto s = L"output." + role;
        for (size_t i = 0; i < std::size(rkeys); i += 2)
            add(s.c_str(), rkeys[i], rkeys[i + 1]);
        WHEN(role == L"left" || role == L"right", add(s.c_str(), L"RenderLive2D", L"1"));
    } std::wstring src = std::move(text_),
    cur;
    text_.clear(); text_.reserve(src.size()); std::set<std::wstring> keys; size_t* sec_end = nullptr;
    bool dup = false, first_nl = true; for (size_t start = 0; start < src.size();) {
        const size_t stop = std::min(src.size(), src.find_first_of(L"\r\n", start));
        const auto line = src.substr(start, stop - start);
        start = stop + (stop < src.size() && src[stop] == L'\r');
        start += (start < src.size() && src[start] == L'\n');
        WHEN(first_nl && start > stop, (newline_ = src.substr(stop, start - stop), first_nl = false));
        bool ignore = dup;
        const auto tr = trim(line);
        if (tr.size() >= 2 && tr.front() == L'[' && tr.back() == L']') {
            cur = lower(trim(tr.substr(1, tr.size() - 2)));
            const auto found = section_ends_.find(cur);
            dup = ignore = found != section_ends_.end() && found->second != std::wstring::npos;
            sec_end = dup ? sec_end : (found == section_ends_.end() ? nullptr : &found->second);
            keys.clear();
        } else if (sec_end && !dup && !tr.empty() && tr[0] != L';') {
            if (const auto eq = tr.find(L'='); eq != std::wstring::npos && eq) {
                const auto k = lower(trim(tr.substr(0, eq))), v = trim(tr.substr(eq + 1));
                ignore = !keys.insert(k).second;
                const auto it = fields.find(cur + L"." + k);
                WHEN(!ignore && it != fields.end(), (it->second.original = it->second.current = v,
                                                     it->second.begin = text_.size() + line.find(L'=') + 1,
                                                     it->second.end = text_.size() + line.size()));
            }
        }
        WHEN(ignore, (duplicates_ = true, text_ += L"; Ignored duplicate: "));
        text_ += line, text_.append(src, stop, start - stop), WHEN(sec_end, *sec_end = text_.size());
    })

FN(
    void Model::seed(), restore_rendering(); static constexpr const wchar_t* kv[]{
        L"display.refresh", L"120", L"display.animationtiming", L"2", L"display.notesmoothing", L"1",
        L"outputs.enabled", L"1", L"outputs.customrouting", L"0", L"outputs.missingmonitor", L"disable"};
    for (size_t i = 0; i < std::size(kv); i += 2) set(kv[i], kv[i + 1]);
    for (std::wstring role : {L"main", L"left", L"right", L"touch"}) {
        const auto s = L"output." + role + L".";
        set(s + L"enabled", role == L"main" ? L"1" : L"0"), set(s + L"monitor", L"primary"),
            set(s + L"mode", L"exclusive"), set(s + L"fit", L"contain");
        for (auto k : {L"x", L"y", L"width", L"height"})
            set(s + k, L"0");
    } for (auto& [id, f] : fields) f.original = f.current = f.current.value_or(f.spec.fallback))

FN(void Model::set(const std::wstring& id, const std::wstring& value), const auto key = lower(id);
   auto& f = fields.at(key); (!f.original && value == f.spec.fallback) ? f.current.reset() : (void)(f.current = value);
   WHEN(loaded.exists, (f.changed() ? (void)pending_.emplace(f.ordinal, key) : (void)pending_.erase(f.ordinal))))
FN(bool Model::dirty() const,
   return loaded.exists ? !pending_.empty()
                        : std::any_of(fields.begin(), fields.end(), [](const auto& p) { return p.second.changed(); }))
FN(bool Model::needs_routing() const,
   if (!on(L"output.main.enabled") || on(L"output.left.enabled") || on(L"output.right.enabled") ||
       on(L"output.touch.enabled") || lower(get(L"output.main.monitor")) != L"primary" ||
       lower(get(L"output.main.mode")) != L"exclusive" || lower(get(L"output.main.fit")) != L"contain") return true;
   for (auto k : {L"refresh", L"x", L"y", L"width", L"height"}) if (get(std::wstring(L"output.main.") + k) !=
                                                                    L"0") return true;
   return false)
FN(void Model::prepare_studio(),
   WHEN(!fields.at(L"output.main.enabled").current && !on(L"output.left.enabled") && !on(L"output.right.enabled") &&
            !on(L"output.touch.enabled"),
        (set(L"output.main.enabled", L"1"),
         WHEN(!fields.at(L"output.main.mode").current, set(L"output.main.mode", L"exclusive"))));
   for (std::wstring role : {L"main", L"left", L"right", L"touch"})
       WHEN(!fields.at(L"output." + role + L".monitor").current, set(L"output." + role + L".monitor", L"primary"));
   set(L"outputs.enabled", L"1"); set(L"outputs.customrouting", needs_routing() ? L"1" : L"0"))
FN(void Model::restore_rendering(),
   for (std::wstring s : {L"display.width=3840", L"display.height=2160", L"display.refresh=60",
                          L"display.animationtiming=0", L"display.notesmoothing=0", L"display.diagnostics=0",
                          L"display.disablelive2d=0", L"display.disablesidecompositing=0",
                          L"output.left.renderlive2d=1", L"outputs.forceresultlive2d=0",
                          L"output.right.renderlive2d=1"}) set(s.substr(0, s.find(L'=')), s.substr(s.find(L'=') + 1)))

FN(
    std::vector<Issue> Model::validate(const std::vector<Monitor>& displays) const, std::vector<Issue> res;
    auto issue = [&](const std::wstring& id, const std::wstring& msg,
                     bool err = true) { res.push_back({id, msg, err}); };
    std::error_code ec; for (const auto& [id, f] : fields) {
        WHEN(id.starts_with(L"backgrounds.") && f.changed() && !get(id).empty() &&
                 (gd::backgrounds::kind(get(id)) == gd::backgrounds::Kind::Invalid ||
                  !std::filesystem::is_regular_file(get(id), ec)),
             issue(id, L"Choose an existing background image or video."));
        WHEN(id.starts_with(L"notes.") && f.changed() && !get(id).empty() &&
                 (gd::notes::kind(get(id)) == gd::notes::Kind::Invalid ||
                  !std::filesystem::is_regular_file(get(id), ec)),
             issue(id, L"Choose an existing note image, WebP or GIF."));
        WHEN(id.starts_with(L"shutters.") && f.changed() && !get(id).empty() &&
                 (gd::shutters::kind(get(id)) == gd::shutters::Kind::Invalid ||
                  !std::filesystem::is_regular_file(get(id), ec)),
             issue(id, L"Choose an existing board image or video."));
    } for (auto name : gd::characters::names) {
        const auto id = L"characters." + lower(name);
        long long n = 0;
        for (std::wstring_view sfx : {L"scale", L"x", L"y"}) {
            const auto fid = id + std::wstring(sfx);
            WHEN(fields.at(fid).changed() &&
                     !number(get(fid), sfx == L"scale" ? 25 : -100, sfx == L"scale" ? 300 : 100, n),
                 issue(fid, L"Invalid character placement."));
        }
        WHEN(fields.at(id).changed() && !get(id).empty() &&
                 (gd::characters::kind(get(id)) == gd::characters::Kind::Invalid ||
                  !std::filesystem::is_regular_file(get(id), ec)),
             issue(id, L"Choose an existing .model3.json, .pmx or image file using its full path."));
    } auto boolean =
                            [&](const std::wstring& id, bool err = true) {
                                WHEN(get(id) != L"0" && get(id) != L"1", issue(id, id + L": choose on or off.", err));
                            };
    auto integer =
        [&](const std::wstring& id, long long lo, long long hi, bool err = true) {
            long long n = 0;
            WHEN(!number(get(id), lo, hi, n),
                 issue(id, id + L": enter " + std::to_wstring(lo) + L" to " + std::to_wstring(hi) + L".", err));
        };
    auto choice =
        [&](const std::wstring& id, const wchar_t* a, const wchar_t* b, bool err = true) {
            const auto v = lower(get(id));
            WHEN(v != a && v != b, issue(id, id + L": choose a valid option.", err));
        };
    boolean(L"launcher.autostartgame"); if (get(L"outputs.enabled") == L"0") return res; long long w = 0, h = 0;
    WHEN(!number(get(L"display.width"), 0, UINT32_MAX, w) || !number(get(L"display.height"), 0, UINT32_MAX, h) ||
             !((w == 1280 && h == 720) || (w == 1920 && h == 1080) || (w == 2560 && h == 1440) ||
               (w == 3840 && h == 2160)),
         issue(L"display.width", L"Choose a supported Main render resolution."));
    integer(L"display.refresh", 60, UINT32_MAX); integer(L"display.animationtiming", 0, 2);
    integer(L"display.handsyncms", 0, 100);
    for (std::wstring k : {L"notesmoothing", L"diagnostics", L"faststartup", L"fastlogin", L"keyboardnavigation",
                           L"experimentalguitar2p", L"handsync", L"autoplay"}) boolean(L"display." + k);
    if (on(L"display.keyboardnavigation")) {
        std::vector<std::pair<std::wstring, gd::navigation::Binding>> assigned;
        for (auto sp : gd::navigation::bindings) {
            const auto id = L"display." + lower(sp.name), val = get(id);
            if (lower(val) == L"off")
                continue;
            const auto b = gd::navigation::parse_binding(val);
            WHEN(!b.first, issue(id, L"Use one supported key, two different keys joined with +, or Off."));
            for (const auto& [other, prev] : assigned)
                WHEN(b.conflicts(prev), issue(id, L"This binding conflicts with " + other + L"."));
            assigned.emplace_back(sp.name, b);
        }
    } boolean(L"outputs.enabled");
    boolean(L"outputs.customrouting", on(L"outputs.enabled"));
    boolean(L"outputs.forceresultlive2d", on(L"outputs.customrouting")); if (!on(L"outputs.customrouting")) return res;
    choice(L"outputs.missingmonitor", L"disable", L"primary", on(L"outputs.enabled"));
    const std::wstring roles[]{L"main", L"left", L"right", L"touch"}; for (const auto& role : roles) {
        const auto pfx = L"output." + role + L".";
        const bool active = on(L"outputs.enabled") && on(pfx + L"enabled");
        boolean(pfx + L"enabled", on(L"outputs.enabled") || fields.at(pfx + L"enabled").changed());
        for (std::wstring_view k :
             {L"x", L"y", L"width", L"height", L"monitor", L"fit", L"renderlive2d", L"mode", L"refresh"}) {
            const auto id = pfx + std::wstring(k);
            const auto it = fields.find(id);
            if (it == fields.end() || (!active && !it->second.current))
                continue;
            const bool err = active || it->second.changed();
            (k == L"x" || k == L"y")            ? integer(id, -65536, 65536, err)
            : (k == L"width" || k == L"height") ? integer(id, 0, 16384, err)
            : k == L"fit"                       ? choice(id, L"contain", L"stretch", err)
            : k == L"mode"                      ? choice(id, L"borderless", L"exclusive", err)
            : k == L"refresh"      ? (lower(get(pfx + L"mode")) == L"exclusive" ? integer(id, 0, 1000, err) : void())
            : k == L"renderlive2d" ? boolean(id, err)
            : !selector_valid(get(id)) ? issue(id, L"Choose a monitor for " + role + L".", err)
                                       : void();
        }
        long long rw = 0, rh = 0, rx = 0, ry = 0;
        WHEN(active && lower(get(pfx + L"mode")) == L"exclusive" && number(get(pfx + L"x"), -65536, 65536, rx) &&
                 number(get(pfx + L"y"), -65536, 65536, ry) && (rx || ry),
             issue(pfx + L"x", L"Exclusive fullscreen requires X and Y to be zero."));
        WHEN((active || fields.at(pfx + L"width").changed() || fields.at(pfx + L"height").changed()) &&
                 number(get(pfx + L"width"), 0, 16384, rw) && number(get(pfx + L"height"), 0, 16384, rh) &&
                 ((rw == 0) != (rh == 0)),
             issue(pfx + L"width", L"Use two positive dimensions, or Full monitor."));
        WHEN(active && selector_valid(get(pfx + L"monitor")) && !match_monitor(displays, get(pfx + L"monitor")),
             issue(pfx + L"monitor",
                   role + L": monitor unavailable; " +
                       (lower(get(L"outputs.missingmonitor")) == L"primary" ? L"primary fallback selected."
                                                                            : L"output will remain off."),
                   false));
    } if (on(L"outputs.enabled")) {
        auto resolve = [&](const std::wstring& pfx) {
            auto m = match_monitor(displays, get(pfx + L"monitor"));
            return (!m && lower(get(L"outputs.missingmonitor")) == L"primary") ? match_monitor(displays, L"primary")
                                                                               : m;
        };
        for (unsigned a = 0; a < 4; ++a)
            for (unsigned b = a + 1; on(L"output." + roles[a] + L".enabled") && b < 4; ++b) {
                const auto pa = L"output." + roles[a] + L".", pb = L"output." + roles[b] + L".";
                const auto *ma = resolve(pa), *mb = resolve(pb);
                WHEN(
                    on(pb + L"enabled") &&
                        (lower(get(pa + L"mode")) == L"exclusive" || lower(get(pb + L"mode")) == L"exclusive") &&
                        (lower(get(pa + L"monitor")) == lower(get(pb + L"monitor")) ||
                         (ma && mb && (lower(ma->device) == lower(mb->device) || EqualRect(&ma->bounds, &mb->bounds)))),
                    issue(pb + L"monitor",
                          roles[a] + L" and " + roles[b] +
                              L": exclusive fullscreen needs a separate monitor for each enabled output."));
            }
    } return res)

FN(
    std::vector<unsigned char> Model::serialize() const,
    if (loaded.exists && !dirty() && !duplicates_ && encoding_ != Encoding::Convert) return loaded.bytes;
    struct Edit {
        const Field* repl = nullptr;
        std::wstring append;
    };
    std::map<size_t, Edit> edits; std::map<std::wstring, std::wstring> missing; std::vector<std::wstring> sections;
    for (const auto& [ord, id] : pending_) {
        const auto& f = fields.at(id);
        if (loaded.exists && f.original) {
            edits[f.begin].repl = &f;
            continue;
        }
        const size_t end = section_ends_.at(f.spec.section);
        auto& blk = end == std::wstring::npos ? missing[f.spec.section] : edits[end].append;
        WHEN(end == std::wstring::npos && blk.empty(), sections.push_back(f.spec.section));
        blk += f.spec.key + L"=" + *f.current + newline_;
    } for (const auto& name : sections) edits[text_.size()]
        .append += L"[" + name + L"]" + newline_ + missing.at(name);
    std::wstring text; size_t cur = 0; for (const auto& [pos, ed] : edits) {
        text.append(text_, cur, pos - cur), cur = pos;
        WHEN(ed.repl, (text += *ed.repl->current, cur = ed.repl->end));
        WHEN(!ed.append.empty() && !text.empty() && text.back() != L'\r' && text.back() != L'\n', text += newline_);
        text += ed.append;
    } text.append(text_, cur);
    if (encoding_ != Encoding::Ansi) return utf16(text); const bool u8 = GetACP() == CP_UTF8; BOOL repl = FALSE;
    const DWORD fl = u8 ? 0 : WC_NO_BEST_FIT_CHARS;
    const int sz = WideCharToMultiByte(u8 ? CP_UTF8 : CP_ACP, fl, text.data(), int(text.size()), nullptr, 0, nullptr,
                                       u8 ? nullptr : &repl);
    if ((!sz && !text.empty()) || repl) return utf16(text); std::vector<unsigned char> bytes(sz);
    WideCharToMultiByte(CP_ACP, fl, text.data(), int(text.size()), reinterpret_cast<char*>(bytes.data()), sz, nullptr,
                        u8 ? nullptr : &repl);
    return bytes)

FN(void Model::save(), for (const auto& i : validate()) if (i.error) throw std::runtime_error(
                           "Correct the invalid settings before saving.");
   atomic_save(path, loaded, serialize()); *this = open(path))

FN(const Monitor* match_monitor(const std::vector<Monitor>& list, const std::wstring& selector),
   const auto s = lower(selector);
   for (const auto& m : list) if ((s == L"primary" && m.primary) || s == lower(m.device) ||
                                  (!m.target.empty() && s == lower(m.target))) return &m;
   return nullptr)
FN(std::vector<Monitor> monitors(), std::vector<Monitor> res; EnumDisplayMonitors(
       nullptr, nullptr,
       [](HMONITOR h, HDC, LPRECT, LPARAM data) -> BOOL {
           MONITORINFOEXW info{};
           info.cbSize = sizeof(info);
           if (!GetMonitorInfoW(h, &info))
               return TRUE;
           Monitor m{info.szDevice, L"", info.szDevice, info.rcMonitor, (info.dwFlags & MONITORINFOF_PRIMARY) != 0};
           DISPLAY_DEVICEW dev{sizeof(dev)};
           WHEN(EnumDisplayDevicesW(info.szDevice, 0, &dev, EDD_GET_DEVICE_INTERFACE_NAME),
                (m.target = dev.DeviceID, m.name = dev.DeviceString));
           reinterpret_cast<std::vector<Monitor>*>(data)->push_back(std::move(m));
           return TRUE;
       },
       reinterpret_cast<LPARAM>(&res));
   std::sort(res.begin(), res.end(), [](const auto& a, const auto& b) { return a.device < b.device; }); return res)
FN(
    std::vector<std::wstring> environment_overrides(), std::vector<std::wstring> res;
    if (auto blk = GetEnvironmentStringsW()) {
        for (auto p = blk; *p; p += wcslen(p) + 1)
            WHEN(lower(p).starts_with(L"gdmod_"), res.emplace_back(p));
        FreeEnvironmentStringsW(blk);
    } return res)
FN(Path studio_executable(), wchar_t exe[32768];
   const auto len = GetModuleFileNameW(nullptr, exe, DWORD(std::size(exe)));
   if (!len || len >= std::size(exe)) throw std::runtime_error("Cannot locate the running launcher."); return Path(exe))
FN(std::wstring auto_start_command(const Path& exe),
   if (!valid_exe(exe)) throw std::invalid_argument("Invalid launcher path for auto-start.");
   return L"\"" + exe.lexically_normal().wstring() + L"\"")

FN(
    AutoStartStatus query_auto_start(const Path& exe, const wchar_t* subkey, const wchar_t* name), AutoStartStatus st;
    if (!valid_exe(exe) || !subkey || !*subkey || !name || !*name) {
        st.error = true;
        return st;
    } RegKey key;
    const LSTATUS op = RegOpenKeyExW(HKEY_CURRENT_USER, subkey, 0, KEY_QUERY_VALUE, &key.h);
    if (op == ERROR_FILE_NOT_FOUND) return st; DWORD type = 0, bytes = 0;
    const LSTATUS pr = op == ERROR_SUCCESS ? RegQueryValueExW(key.h, name, nullptr, &type, nullptr, &bytes) : op;
    if (pr == ERROR_FILE_NOT_FOUND ||
        (pr == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ) && !bytes)) return st;
    if (pr != ERROR_SUCCESS) {
        st.error = true;
        return st;
    } if (type != REG_SZ && type != REG_EXPAND_SZ) {
        st.other_path = true;
        return st;
    } std::vector<wchar_t>
        buf((bytes + sizeof(wchar_t) - 1) / sizeof(wchar_t) + 1, 0);
    DWORD rd = DWORD(buf.size() * sizeof(wchar_t));
    if (RegQueryValueExW(key.h, name, nullptr, &type, reinterpret_cast<LPBYTE>(buf.data()), &rd) != ERROR_SUCCESS) {
        st.error = true;
        return st;
    } if ((st.registered = buf.data()).empty()) return st;
    auto norm = trim(st.registered);
    norm = (norm.size() >= 2 && norm.front() == L'"' && norm.back() == L'"') ? norm.substr(1, norm.size() - 2) : norm;
    const auto cur = Path(norm).lexically_normal().wstring(), tgt = exe.lexically_normal().wstring();
    (!cur.empty() && !_wcsicmp(cur.c_str(), tgt.c_str())) ? (st.enabled = true) : (st.other_path = true); return st)
FN(
    AutoStartStatus set_auto_start(const Path& exe, bool enable, const wchar_t* subkey, const wchar_t* name),
    AutoStartStatus st;
    if (!valid_exe(exe) || !subkey || !*subkey || !name || !*name) {
        st.error = true;
        return st;
    } if (enable) {
        const auto cmd = auto_start_command(exe);
        RegKey key;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, subkey, 0, nullptr, 0, KEY_SET_VALUE | KEY_QUERY_VALUE, nullptr, &key.h,
                            nullptr) != ERROR_SUCCESS ||
            RegSetValueExW(key.h, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(cmd.c_str()),
                           DWORD((cmd.size() + 1) * sizeof(wchar_t))) != ERROR_SUCCESS) {
            st.error = true;
            return st;
        }
        return query_auto_start(exe, subkey, name);
    } if (const auto cur = query_auto_start(exe, subkey, name); cur.error || !cur.enabled) return cur;
    RegKey key; const LSTATUS op = RegOpenKeyExW(HKEY_CURRENT_USER, subkey, 0, KEY_SET_VALUE | KEY_QUERY_VALUE, &key.h);
    if (op != ERROR_SUCCESS) {
        WHEN(op != ERROR_FILE_NOT_FOUND, st.error = true);
        return st;
    } const LSTATUS del = RegDeleteValueW(key.h, name);
    st = query_auto_start(exe, subkey, name);
    WHEN(del != ERROR_SUCCESS && del != ERROR_FILE_NOT_FOUND, st.error = true); return st)

FN(
    std::wstring extra_error(const std::wstring& flags), if (flags.empty()) return {};
    if (flags.front() != L'-' || flags.find_first_of(L"\r\n") != flags.npos) return L"launchSyntax";
    bool quoted = false; unsigned sl = 0;
    for (auto c : flags) quoted ^= (c == L'"' && sl % 2 == 0), sl = c == L'\\' ? sl + 1 : 0; int argc = 0;
    std::unique_ptr<LPWSTR, decltype(&LocalFree)> args(
        quoted ? nullptr : CommandLineToArgvW((L"spice64.exe " + flags).c_str(), &argc), LocalFree);
    if (!args) return L"launchSyntax"; for (int i = 1; i < argc; ++i) {
        auto fl = lower(args.get()[i]);
        fl.erase(0, fl.find_first_not_of(L'-')), fl = fl.substr(0, fl.find(L'='));
        WHEN(fl.starts_with(L"sp2x-"), fl.erase(0, 5));
        if (fl == L"e" || fl == L"a" || fl == L"v" || fl == L"gdalayout" || fl == L"gdaonewindow" ||
            fl == L"cmdoverride")
            return L"launchConflict";
        if ((fl == L"k" || fl == L"z") && (i + 1 == argc || !*args.get()[i + 1] || *args.get()[i + 1] == L'-' ||
                                           lower(Path(args.get()[i + 1]).filename().wstring()) == L"gd-arena-fix.dll"))
            return (i + 1 == argc || !*args.get()[i + 1] || *args.get()[i + 1] == L'-') ? L"launchSyntax"
                                                                                        : L"launchConflict";
    } return {})

FN(
    LaunchPlan plan_game(const Path& root, const Model& model, const std::wstring& instrument),
    if (instrument != L"drum" && instrument != L"guitar") throw std::invalid_argument("Invalid cabinet selection.");
    const bool gf = instrument == L"guitar";
    const std::wstring ea3 = gf ? L"prop/ea3-config-gf.xml" : L"prop/ea3-config-dm.xml",
    app = gf ? L"prop/app-config-jc.xml" : L"prop/app-config-jd.xml",
    avs = gf ? L"prop/avs-config-jc.xml" : L"prop/avs-config-jd.xml";
    LaunchPlan p{root, model.needs_routing()};
    if (!root.is_absolute() || model.path != studio_ini(root)) {
        p.error = L"launchLocation";
        return p;
    } p.command = L"spice64.exe -cmdoverride -e " + ea3 + L" -a " + app + L" -v " + avs +
                  (p.routed ? L" -gdalayout 4" : L" -gdalayout 1") + L" -k gd-arena-fix.dll";
    p.extra = trim(model.get(L"launcher.extraflags"));
    if (p.command.size() + 1 + p.extra.size() >= 32767 || !(p.error = extra_error(p.extra)).empty()) {
        WHEN(p.error.empty(), p.error = L"launchTooLong");
        return p;
    } std::error_code ec;
    for (const Path& req : {Path(L"spice64.exe"), Path(ea3), Path(app), Path(avs), Path(L"modules/gd-arena-fix.dll")})
        WHEN(p.error.empty() && !std::filesystem::is_regular_file(p.root / req, ec),
             (p.error = L"launchMissing", p.detail = req.generic_wstring()));
    return p)
FN(
    bool game_running(const Path& root), const auto exe = (root / L"spice64.exe").wstring();
    Handle snap{CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)}; PROCESSENTRY32W e{sizeof(e)};
    for (BOOL ok = snap.v != INVALID_HANDLE_VALUE && Process32FirstW(snap.v, &e); ok;
         ok = Process32NextW(
             snap.v, &e)) if (!_wcsicmp(e.szExeFile,
                                        L"spice64.exe")) if (HANDLE pr = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,
                                                                                     FALSE, e.th32ProcessID)) {
        wchar_t img[32768];
        DWORD len = DWORD(std::size(img));
        const bool found = QueryFullProcessImageNameW(pr, 0, img, &len) && !_wcsicmp(img, exe.c_str());
        CloseHandle(pr);
        if (found)
            return true;
    } return false)
FN(HANDLE start_game(LaunchPlan& plan),
   if (!plan.error.empty() || (game_running(plan.root) && !(plan.error = L"launchRunning").empty())) return nullptr;
   auto cmd = plan.command + (plan.extra.empty() ? L"" : L" " + plan.extra); STARTUPINFOW si{sizeof(si)};
   PROCESS_INFORMATION pi{};
   return !CreateProcessW((plan.root / L"spice64.exe").c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr,
                          plan.root.c_str(), &si, &pi)
              ? (plan.error = L"launchFailed", plan.detail = L"Win32 " + std::to_wstring(GetLastError()), nullptr)
              : (CloseHandle(pi.hThread), pi.hProcess))

FN(std::vector<Monitor> probe_displays(), auto displays = monitors(); Microsoft::WRL::ComPtr<IDirect3D9Ex> fac;
   if (SUCCEEDED(Direct3DCreate9Ex(D3D_SDK_VERSION, &fac))) for (auto& m : displays)
       m.modes = gd::display::enumerate(fac.Get(), m.device);
   return displays)
FN(
    DisplayCheck check_displays(const Model& model, const std::vector<Monitor>& displays), DisplayCheck res;
    const bool routed = model.needs_routing(); bool has_out = false;
    auto fmt_r = [](unsigned hz) { return std::to_wstring(hz) + L" Hz"; };
    auto fmt_m = [&](unsigned w, unsigned h,
                     unsigned hz) { return std::to_wstring(w) + L"×" + std::to_wstring(h) + L" @ " + fmt_r(hz); };
    for (std::wstring role : {L"main", L"touch", L"left", L"right"}) {
        const auto pfx = L"output." + role + L".";
        if (!model.on(pfx + L"enabled"))
            continue;
        const auto sel = model.get(pfx + L"monitor");
        auto mon = match_monitor(displays, sel);
        if (!mon) {
            mon = lower(model.get(L"outputs.missingmonitor")) == L"primary" ? match_monitor(displays, L"primary") : mon;
            res.issues.push_back({mon ? L"fallbackDisplay" : L"missingDisplay", role, sel});
            if (!mon)
                continue;
        }
        const bool cad = !has_out;
        has_out = true;
        const auto& modes = mon->modes;
        const unsigned dw = mon->bounds.right - mon->bounds.left, dh = mon->bounds.bottom - mon->bounds.top;
        unsigned hz = modes.desktop.RefreshRate;
        const bool excl = routed && lower(model.get(pfx + L"mode")) == L"exclusive";
        if (!hz || (excl && !modes.complete)) {
            res.issues.push_back({L"unknownModes", role, mon->device});
            continue;
        }
        if (excl) {
            auto rd = [&](const wchar_t* k, unsigned fb) {
                const auto v = std::stoul(model.get(pfx + k));
                return v ? unsigned(v) : fb;
            };
            const auto w = rd(L"width", dw), h = rd(L"height", dh);
            if (hz = rd(L"refresh", hz); !modes.find(w, h, hz)) {
                res.blocked = true;
                DisplayIssue iss{L"unsupportedMode", role, mon->device,
                                 fmt_m(w, h, hz),    L"",  fmt_m(dw, dh, modes.desktop.RefreshRate)};
                const D3DDISPLAYMODEEX* ch = modes.find(w, h, 0);
                auto dist = [hz](UINT r) { return r > hz ? r - hz : hz - r; };
                for (const auto& m : modes.progressive)
                    ch = (!modes.find(w, h, 0) && m.Width == w && m.Height == h && m.RefreshRate <= 1000 &&
                          (!ch || dist(m.RefreshRate) < dist(ch->RefreshRate)))
                             ? &m
                             : ch;
                if (ch = ch ? ch : modes.find(dw, dh, 0); ch) {
                    hz = ch->RefreshRate, iss.suggested = fmt_m(ch->Width, ch->Height, hz);
                    WHEN(ch->Width != w || ch->Height != h,
                         res.changes[pfx + L"width"] = res.changes[pfx + L"height"] = L"0");
                    res.changes[pfx + L"refresh"] = std::to_wstring(hz);
                } else
                    res.fixable = false;
                res.issues.push_back(std::move(iss));
            }
        }
        const auto t = unsigned(std::stoul(model.get(L"display.refresh")));
        WHEN(cad && t > hz, (res.issues.push_back({L"timingMismatch", role, mon->device, fmt_r(t), fmt_r(hz)}),
                             WHEN(hz >= 60, res.changes[L"display.refresh"] = std::to_wstring(hz))));
    } WHEN(!has_out, (res.blocked = true, res.fixable = false, res.issues.push_back({L"noOutputs", L"main"})));
    return res)

FN(
    void SpiceLaunchOptions::read(std::string_view line, DiagnosticFacts& facts), const auto text = trim_sv(line);
    if (text.ends_with("I:launcher: arguments:")) return (void)(in_arguments = true, facts[L"spiceArguments"] = L"1");
    if (in_arguments && !line.empty() && (line.front() == ' ' || line.front() == '\t') && text.starts_with('-')) {
        const auto end = text.find_first_of(" \t");
        return record_flag(facts, text.substr(1, end == text.npos ? end : end - 1),
                           end == text.npos ? std::string_view{} : trim_sv(text.substr(end)));
    } in_arguments = false;
    constexpr std::string_view mk = "W:launcher: multiple values for -"; const auto pos = text.find(mk);
    const auto det = pos == text.npos ? std::string_view{} : text.substr(pos + mk.size());
    const auto c = det.find(", "); if (c == det.npos) return; const auto res = det.substr(c + 2);
    for (auto [pfx, src] : {std::pair<std::string_view, std::string_view>{"command line args take precedence: ", "cli"},
                            {"spicecfg values take precedence: ", "cfg"}})
        WHEN(res.starts_with(pfx), record_flag(facts, det.substr(0, c), trim_sv(res.substr(pfx.size())), src)))
} // namespace editor
#undef FN
#undef WHEN
