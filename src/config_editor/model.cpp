#include "model.h"
#include "../key_bindings.h"
#include "../character_paths.h"
#include "../background_paths.h"
#include <algorithm>
#include <atomic>
#include <limits>
#include <set>
#include <stdexcept>
#include <cwctype>

namespace editor {
namespace {
struct Handle {
    HANDLE value = INVALID_HANDLE_VALUE;
    ~Handle() {
        if (value != INVALID_HANDLE_VALUE)
            CloseHandle(value);
    }
};
[[noreturn]] void fail(const char* operation) {
    throw std::runtime_error(std::string(operation) + " (Windows error " + std::to_string(GetLastError()) + ")");
}
std::wstring decode(const unsigned char* data, size_t size, UINT cp, DWORD flags = 0) {
    if (!size)
        return {};
    int count = MultiByteToWideChar(cp, flags, reinterpret_cast<const char*>(data), int(size), nullptr, 0);
    if (!count)
        fail("Cannot decode configuration");
    std::wstring result(count, 0);
    MultiByteToWideChar(cp, flags, reinterpret_cast<const char*>(data), int(size), result.data(), count);
    return result;
}
std::optional<std::wstring> section(const std::wstring& line) {
    auto s = trim(line);
    if (s.size() >= 2 && s.front() == L'[' && s.back() == L']')
        return lower(trim(s.substr(1, s.size() - 2)));
    return {};
}
std::optional<std::pair<std::wstring, std::wstring>> key_value(const std::wstring& line) {
    auto s = trim(line);
    if (s.empty() || s[0] == L';')
        return {};
    auto eq = s.find(L'=');
    if (eq == std::wstring::npos || !eq)
        return {};
    return std::pair(lower(trim(s.substr(0, eq))), trim(s.substr(eq + 1)));
}
std::vector<unsigned char> utf16(const std::wstring& s) {
    std::vector<unsigned char> result(2 + s.size() * sizeof(wchar_t));
    result[0] = 0xff;
    result[1] = 0xfe;
    memcpy(result.data() + 2, s.data(), s.size() * sizeof(wchar_t));
    return result;
}
std::wstring unique_suffix() {
    static std::atomic<unsigned> serial{};
    SYSTEMTIME t{};
    GetLocalTime(&t);
    wchar_t value[128]{};
    swprintf_s(value, L"%04u%02u%02u-%02u%02u%02u-%03u-%lu-%u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute,
               t.wSecond, t.wMilliseconds, GetCurrentProcessId(), ++serial);
    return value;
}
void atomic_save(const Path& path, const Snapshot& expected, const std::vector<unsigned char>& bytes) {
    if (!(read_file(path) == expected))
        throw std::runtime_error("The file changed on disk. Reload before saving.");
    if (expected.exists && expected.bytes == bytes)
        return;
    Path temporary = path;
    temporary += L".tmp-" + unique_suffix();
    try {
        {
            Handle file{
                CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr)};
            if (file.value == INVALID_HANDLE_VALUE)
                fail("Cannot create temporary configuration");
            DWORD written = 0;
            if (!WriteFile(file.value, bytes.data(), DWORD(bytes.size()), &written, nullptr) || written != bytes.size())
                fail("Cannot write configuration");
            if (!FlushFileBuffers(file.value))
                fail("Cannot flush configuration");
        }
        if (!(read_file(path) == expected))
            throw std::runtime_error("The file changed during Save. Reload before saving.");
        if (expected.exists) {
            if (!ReplaceFileW(path.c_str(), temporary.c_str(), nullptr, 0, nullptr, nullptr))
                fail("Cannot replace configuration");
        } else if (!MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_WRITE_THROUGH)) {
            fail("Cannot create configuration");
        }
    } catch (...) {
        DeleteFileW(temporary.c_str()); // Only our uniquely created temporary file.
        throw;
    }
}
} // namespace
std::wstring lower(std::wstring value) {
    std::transform(value.begin(), value.end(), value.begin(), [](wchar_t c) { return wchar_t(towlower(c)); });
    return value;
}
std::wstring trim(const std::wstring& value) {
    auto first = value.find_first_not_of(L" \t\r\n");
    if (first == std::wstring::npos)
        return {};
    return value.substr(first, value.find_last_not_of(L" \t\r\n") - first + 1);
}
std::wstring Spec::id() const {
    return section + L"." + lower(key);
}
std::wstring Field::value() const {
    return current.value_or(spec.fallback);
}
bool Field::changed() const {
    return original != current;
}
bool number(const std::wstring& text, long long minimum, long long maximum, long long& result) {
    if (text.empty() || text.size() > (minimum < 0 ? 11u : 10u))
        return false;
    size_t i = 0;
    bool negative = text[0] == L'-';
    if (negative || text[0] == L'+') {
        if (minimum >= 0 || text.size() == 1)
            return false;
        ++i;
    }
    unsigned long long n = 0;
    for (; i < text.size(); ++i) {
        if (text[i] < L'0' || text[i] > L'9')
            return false;
        n = n * 10 + text[i] - L'0';
        if (n > 4294967295ULL)
            return false;
    }
    result = negative ? -static_cast<long long>(n) : static_cast<long long>(n);
    return result >= minimum && result <= maximum;
}
bool selector_valid(const std::wstring& value) {
    auto s = lower(value);
    if (s == L"primary")
        return true;
    if (s.starts_with(L"\\\\?\\") && s.size() > 4)
        return true;
    const std::wstring prefix = L"\\\\.\\display";
    if (!s.starts_with(prefix) || s.size() == prefix.size())
        return false;
    auto suffix = s.substr(prefix.size());
    return suffix != L"0" &&
           std::all_of(suffix.begin(), suffix.end(), [](wchar_t c) { return c >= L'0' && c <= L'9'; });
}
Snapshot read_file(const Path& path) {
    Handle file{CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};
    if (file.value == INVALID_HANDLE_VALUE) {
        auto error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
            return {};
        fail("Cannot read configuration");
    }
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file.value, &size))
        fail("Cannot read configuration size");
    if (size.QuadPart > 8 * 1024 * 1024)
        throw std::runtime_error("Configuration exceeds the 8 MiB editor limit.");
    Snapshot result{true, std::vector<unsigned char>(size_t(size.QuadPart))};
    DWORD count = 0;
    if (!ReadFile(file.value, result.bytes.data(), DWORD(result.bytes.size()), &count, nullptr) ||
        count != result.bytes.size())
        fail("Cannot read complete configuration");
    return result;
}
Model Model::open(const Path& file) {
    Model model;
    model.path = std::filesystem::absolute(file);
    model.loaded = read_file(model.path);
    const auto& b = model.loaded.bytes;
    if (b.size() >= 2 && ((b[0] == 0xff && b[1] == 0xfe) || (b[0] == 0xfe && b[1] == 0xff))) {
        if (b.size() % 2)
            throw std::runtime_error("Truncated UTF-16 configuration.");
        bool little = b[0] == 0xff;
        for (size_t i = 2; i < b.size(); i += 2)
            model.text_ += wchar_t(little ? (b[i] | unsigned(b[i + 1]) << 8) : (unsigned(b[i]) << 8 | b[i + 1]));
        model.encoding_ = little ? Encoding::Utf16 : Encoding::Convert;
    } else if (b.size() >= 3 && b[0] == 0xef && b[1] == 0xbb && b[2] == 0xbf) {
        model.text_ = decode(b.data() + 3, b.size() - 3, CP_UTF8, MB_ERR_INVALID_CHARS);
        model.encoding_ = Encoding::Convert;
    } else {
        bool non_ascii = std::any_of(b.begin(), b.end(), [](auto c) { return c >= 128; });
        if (non_ascii && MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, reinterpret_cast<const char*>(b.data()),
                                             int(b.size()), nullptr, 0)) {
            model.text_ = decode(b.data(), b.size(), CP_UTF8, MB_ERR_INVALID_CHARS);
            model.encoding_ = Encoding::Convert;
        } else
            model.text_ = decode(b.data(), b.size(), CP_ACP);
    }
    if (model.text_.find(L'\0') != std::wstring::npos)
        throw std::runtime_error("Configuration contains a NUL character.");
    if (model.encoding_ == Encoding::Convert)
        model.encoding_warning = L"Save will convert this file to UTF-16 LE for game compatibility.";
    model.parse();
    if (!model.loaded.exists)
        model.seed();
    return model;
}
void Model::parse() {
    auto add = [&](const wchar_t* section_name, const wchar_t* key, const wchar_t* fallback) {
        Spec spec{section_name, key, fallback};
        const auto ordinal = fields.size();
        auto id = spec.id();
        if (!loaded.exists)
            pending_.emplace(ordinal, id);
        fields.emplace(std::move(id), Field{std::move(spec), {}, {}, ordinal});
        section_ends_.try_emplace(section_name, std::wstring::npos);
    };
    for (auto [key, value] : {std::pair{L"Width", L"1920"},
                              {L"Height", L"1080"},
                              {L"Refresh", L"60"},
                              {L"AnimationTiming", L"0"},
                              {L"NoteSmoothing", L"1"},
                              {L"Diagnostics", L"0"},
                              {L"DisableLive2D", L"1"},
                              {L"DisableSideCompositing", L"1"}})
        add(L"display", key, value);
    add(L"display", L"KeyboardNavigation", L"0");
    add(L"display", L"FastLogin", L"0");
    add(L"display", L"ExperimentalGuitar2P", L"0");
    add(L"display", L"AutoPlay", L"0");
    add(L"display", L"FastStartup", L"0");
    add(L"launcher", L"ExtraFlags", L"");
    add(L"backgrounds", L"SongSelect", L"");
    add(L"backgrounds", L"Gameplay", L"");
    for (auto key : gd::backgrounds::difficulty_keys)
        add(L"backgrounds", key, L"");
    add(L"backgrounds", L"ScoreResult", L"");
    add(L"characters", L"AutoFit", L"1");
    for (auto name : gd::characters::names) {
        add(L"characters", name, L"");
        add(L"characters", (std::wstring(name) + L"Scale").c_str(), L"100");
        add(L"characters", (std::wstring(name) + L"X").c_str(), L"0");
        add(L"characters", (std::wstring(name) + L"Y").c_str(), L"0");
    }
    for (auto spec : gd::navigation::bindings)
        add(L"display", spec.name, spec.fallback);
    add(L"outputs", L"Enabled", L"0");
    add(L"outputs", L"CustomRouting", L"1");
    add(L"outputs", L"ForceResultLive2D", L"0");
    add(L"outputs", L"MissingMonitor", L"disable");
    for (auto role : {L"main", L"left", L"right", L"touch"}) {
        auto s = L"output." + std::wstring(role);
        for (auto [key, value] : {std::pair{L"Enabled", L"0"},
                                  {L"Monitor", L""},
                                  {L"Mode", L"borderless"},
                                  {L"Refresh", L"0"},
                                  {L"X", L"0"},
                                  {L"Y", L"0"},
                                  {L"Width", L"0"},
                                  {L"Height", L"0"},
                                  {L"Fit", L"contain"}})
            add(s.c_str(), key, value);
        if (s == L"output.left" || s == L"output.right")
            add(s.c_str(), L"RenderLive2D", L"1");
    }
    // Index once when opening. Ignored duplicates remain visible as comments
    // and never become active when a missing key is added to the first section.
    std::wstring source = std::move(text_);
    text_.clear();
    text_.reserve(source.size());
    std::set<std::wstring> keys;
    std::wstring current;
    size_t* section_end = nullptr;
    bool duplicate = false, first_ending = true;
    for (size_t start = 0; start < source.size();) {
        const size_t stop = std::min(source.size(), source.find_first_of(L"\r\n", start));
        const auto line = source.substr(start, stop - start);
        start = stop;
        if (start < source.size() && source[start] == L'\r')
            ++start;
        if (start < source.size() && source[start] == L'\n')
            ++start;
        if (first_ending && start > stop) {
            newline_ = source.substr(stop, start - stop);
            first_ending = false;
        }
        bool ignore = duplicate;
        if (auto name = section(line)) {
            current = *name;
            auto found = section_ends_.find(current);
            duplicate = ignore = found != section_ends_.end() && found->second != std::wstring::npos;
            if (!duplicate)
                section_end = found == section_ends_.end() ? nullptr : &found->second;
            keys.clear();
        } else if (section_end && !duplicate) {
            if (auto kv = key_value(line)) {
                ignore = !keys.insert(kv->first).second;
                auto it = fields.find(current + L"." + kv->first);
                if (!ignore && it != fields.end()) {
                    auto& field = it->second;
                    field.original = field.current = kv->second;
                    field.begin = text_.size() + line.find(L'=') + 1;
                    field.end = text_.size() + line.size();
                }
            }
        }
        if (ignore) {
            duplicates_ = true;
            text_ += L"; Ignored duplicate: ";
        }
        text_ += line;
        text_.append(source, stop, start - stop);
        if (section_end)
            *section_end = text_.size();
    }
}
void Model::seed() {
    restore_rendering();
    set(L"display.refresh", L"120");
    set(L"display.animationtiming", L"2");
    set(L"display.notesmoothing", L"1");
    set(L"outputs.enabled", L"1");
    set(L"outputs.customrouting", L"0");
    set(L"outputs.missingmonitor", L"disable");
    for (auto role : {L"main", L"left", L"right", L"touch"}) {
        auto s = L"output." + std::wstring(role) + L".";
        set(s + L"enabled", std::wstring(role) == L"main" ? L"1" : L"0");
        set(s + L"monitor", L"primary");
        set(s + L"mode", L"exclusive");
        for (auto key : {L"x", L"y", L"width", L"height"})
            set(s + key, L"0");
        set(s + L"fit", L"contain");
    }
    for (auto& [id, field] : fields) {
        if (!field.current)
            field.current = field.spec.fallback;
        field.original = field.current;
    }
}
std::wstring Model::get(const std::wstring& id) const {
    return fields.at(lower(id)).value();
}
bool Model::on(const std::wstring& id) const {
    return get(id) == L"1";
}
void Model::set(const std::wstring& id, const std::wstring& value) {
    const auto key = lower(id);
    auto& f = fields.at(key);
    // Reverting an absent key to its fallback must not insert it.
    if (!f.original && value == f.spec.fallback)
        f.current.reset();
    else
        f.current = value;
    if (loaded.exists) {
        if (f.changed())
            pending_.emplace(f.ordinal, key);
        else
            pending_.erase(f.ordinal);
    }
}
bool Model::dirty() const {
    if (loaded.exists)
        return !pending_.empty();
    return std::any_of(fields.begin(), fields.end(), [](const auto& p) { return p.second.changed(); });
}
bool Model::needs_routing() const {
    // Only the default main screen can use Spice's single-window touch overlay.
    // Independent placement requires all four native sources, even for two outputs.
    if (!on(L"output.main.enabled") || on(L"output.left.enabled") || on(L"output.right.enabled") ||
        on(L"output.touch.enabled"))
        return true;
    if (lower(get(L"output.main.monitor")) != L"primary" || lower(get(L"output.main.mode")) != L"exclusive" ||
        lower(get(L"output.main.fit")) != L"contain")
        return true;
    for (auto key : {L"refresh", L"x", L"y", L"width", L"height"})
        if (get(std::wstring(L"output.main.") + key) != L"0")
            return true;
    return false;
}
void Model::prepare_studio() {
    // Pre-routing INIs have no assignments. Preserve explicit all-off layouts.
    if (!fields.at(L"output.main.enabled").current && !on(L"output.left.enabled") && !on(L"output.right.enabled") &&
        !on(L"output.touch.enabled")) {
        set(L"output.main.enabled", L"1");
        if (!fields.at(L"output.main.mode").current)
            set(L"output.main.mode", L"exclusive");
    }
    for (auto role : {L"main", L"left", L"right", L"touch"}) {
        auto monitor = L"output." + std::wstring(role) + L".monitor";
        if (!fields.at(monitor).current)
            set(monitor, L"primary");
    }
    set(L"outputs.enabled", L"1");
    set(L"outputs.customrouting", needs_routing() ? L"1" : L"0");
}
void Model::restore_rendering() {
    for (auto [key, value] : {std::pair{L"width", L"3840"},
                              {L"height", L"2160"},
                              {L"refresh", L"60"},
                              {L"animationtiming", L"0"},
                              {L"notesmoothing", L"0"},
                              {L"diagnostics", L"0"},
                              {L"disablelive2d", L"0"},
                              {L"disablesidecompositing", L"0"}})
        set(L"display." + std::wstring(key), value);
    set(L"output.left.renderlive2d", L"1");
    set(L"outputs.forceresultlive2d", L"0");
    set(L"output.right.renderlive2d", L"1");
}
std::vector<Issue> Model::validate(const std::vector<Monitor>& displays) const {
    std::vector<Issue> result;
    for (const auto& [id, field] : fields) {
        if (!id.starts_with(L"backgrounds.") || !field.changed() || get(id).empty())
            continue;
        std::error_code error;
        if (gd::backgrounds::kind(get(id)) == gd::backgrounds::Kind::Invalid ||
            !std::filesystem::is_regular_file(get(id), error))
            result.push_back({id, L"Choose an existing background image or video.", true});
    }
    for (auto name : gd::characters::names) {
        const auto id = L"characters." + lower(name);
        for (auto suffix : {L"scale", L"x", L"y"}) {
            long long n;
            const bool scale = std::wstring_view(suffix) == L"scale";
            if (fields.at(id + suffix).changed() && !number(get(id + suffix), scale ? 25 : -100, scale ? 300 : 100, n))
                result.push_back({id + suffix, L"Invalid character placement.", true});
        }
        if (!fields.at(id).changed() || get(id).empty())
            continue;
        std::error_code error;
        if (gd::characters::kind(get(id)) == gd::characters::Kind::Invalid ||
            !std::filesystem::is_regular_file(get(id), error))
            result.push_back({id, L"Choose an existing .model3.json or .pmx file using its full path.", true});
    }
    // Switching the plugin off must also work with a broken, inactive layout.
    if (get(L"outputs.enabled") == L"0")
        return result;
    auto issue = [&](const std::wstring& id, const std::wstring& message, bool error = true) {
        result.push_back({id, message, error});
    };
    auto integer = [&](const std::wstring& id, long long lo, long long hi, bool error = true) {
        long long n = 0;
        if (!number(get(id), lo, hi, n)) {
            issue(id, id + L": enter " + std::to_wstring(lo) + L" to " + std::to_wstring(hi) + L".", error);
            return false;
        }
        return true;
    };
    auto boolean = [&](const std::wstring& id, bool error = true) {
        if (get(id) != L"0" && get(id) != L"1")
            issue(id, id + L": choose on or off.", error);
    };
    auto choice = [&](const std::wstring& id, const wchar_t* a, const wchar_t* b, bool error = true) {
        auto value = lower(get(id));
        if (value != a && value != b)
            issue(id, id + L": choose a valid option.", error);
    };
    auto w = get(L"display.width"), h = get(L"display.height");
    long long width = 0, height = 0;
    if (!number(w, 0, UINT32_MAX, width) || !number(h, 0, UINT32_MAX, height) ||
        !((width == 1280 && height == 720) || (width == 1920 && height == 1080) || (width == 2560 && height == 1440) ||
          (width == 3840 && height == 2160)))
        issue(L"display.width", L"Choose a supported Main render resolution.");
    integer(L"display.refresh", 60, UINT32_MAX);
    integer(L"display.animationtiming", 0, 2);
    for (auto key : {L"notesmoothing", L"diagnostics", L"faststartup", L"fastlogin", L"keyboardnavigation",
                     L"experimentalguitar2p", L"autoplay"})
        boolean(L"display." + std::wstring(key));
    if (on(L"display.keyboardnavigation")) {
        std::vector<std::pair<std::wstring, gd::navigation::Binding>> assigned;
        for (auto spec : gd::navigation::bindings) {
            const auto id = L"display." + lower(spec.name);
            const auto value = get(id);
            if (lower(value) == L"off")
                continue;
            auto binding = gd::navigation::parse_binding(value);
            if (!binding.first)
                issue(id, L"Use one supported key, two different keys joined with +, or Off.");
            for (const auto& [other, previous] : assigned)
                if (binding.conflicts(previous))
                    issue(id, L"This binding conflicts with " + other + L".");
            assigned.emplace_back(spec.name, binding);
        }
    }
    boolean(L"outputs.enabled");
    boolean(L"outputs.customrouting", on(L"outputs.enabled"));
    boolean(L"outputs.forceresultlive2d", on(L"outputs.customrouting"));
    if (!on(L"outputs.customrouting"))
        return result;
    choice(L"outputs.missingmonitor", L"disable", L"primary", on(L"outputs.enabled"));
    for (auto role : {L"main", L"left", L"right", L"touch"}) {
        auto prefix = L"output." + std::wstring(role) + L".";
        bool active = on(L"outputs.enabled") && on(prefix + L"enabled");
        boolean(prefix + L"enabled", on(L"outputs.enabled") || fields.at(prefix + L"enabled").changed());
        for (auto key : {L"x", L"y", L"width", L"height", L"monitor", L"fit", L"renderlive2d", L"mode", L"refresh"}) {
            auto id = prefix + key;
            auto found = fields.find(id);
            if (found == fields.end() || (!active && !found->second.current))
                continue;
            bool error = active || found->second.changed();
            if (std::wstring(key) == L"x" || std::wstring(key) == L"y")
                integer(id, -65536, 65536, error);
            else if (std::wstring(key) == L"width" || std::wstring(key) == L"height")
                integer(id, 0, 16384, error);
            else if (std::wstring(key) == L"fit")
                choice(id, L"contain", L"stretch", error);
            else if (std::wstring(key) == L"mode")
                choice(id, L"borderless", L"exclusive", error);
            else if (std::wstring(key) == L"refresh") {
                if (lower(get(prefix + L"mode")) == L"exclusive")
                    integer(id, 0, 1000, error);
            } else if (std::wstring(key) == L"renderlive2d")
                boolean(id, error);
            else if (!selector_valid(get(id)))
                issue(id, L"Choose a monitor for " + std::wstring(role) + L".", error);
        }
        long long rw = 0, rh = 0;
        if (active && lower(get(prefix + L"mode")) == L"exclusive") {
            long long x = 0, y = 0;
            if (number(get(prefix + L"x"), -65536, 65536, x) && number(get(prefix + L"y"), -65536, 65536, y) &&
                (x || y))
                issue(prefix + L"x", L"Exclusive fullscreen requires X and Y to be zero.");
        }
        if ((active || fields.at(prefix + L"width").changed() || fields.at(prefix + L"height").changed()) &&
            number(get(prefix + L"width"), 0, 16384, rw) && number(get(prefix + L"height"), 0, 16384, rh) &&
            ((rw == 0) != (rh == 0)))
            issue(prefix + L"width", L"Use two positive dimensions, or Full monitor.");
        if (active && selector_valid(get(prefix + L"monitor")) && !match_monitor(displays, get(prefix + L"monitor")))
            issue(prefix + L"monitor",
                  std::wstring(role) + L": monitor unavailable; " +
                      (lower(get(L"outputs.missingmonitor")) == L"primary" ? L"primary fallback selected."
                                                                           : L"output will remain off."),
                  false);
    }
    if (on(L"outputs.enabled")) {
        const std::wstring roles[]{L"main", L"left", L"right", L"touch"};
        for (unsigned a = 0; a < 4; ++a) {
            const auto first = L"output." + roles[a] + L".";
            if (!on(first + L"enabled"))
                continue;
            const Monitor* ma = match_monitor(displays, get(first + L"monitor"));
            if (!ma && lower(get(L"outputs.missingmonitor")) == L"primary")
                ma = match_monitor(displays, L"primary");
            for (unsigned b = a + 1; b < 4; ++b) {
                const auto second = L"output." + roles[b] + L".";
                if (!on(second + L"enabled") ||
                    (lower(get(first + L"mode")) != L"exclusive" && lower(get(second + L"mode")) != L"exclusive"))
                    continue;
                const Monitor* mb = match_monitor(displays, get(second + L"monitor"));
                if (!mb && lower(get(L"outputs.missingmonitor")) == L"primary")
                    mb = match_monitor(displays, L"primary");
                const bool same_selector = lower(get(first + L"monitor")) == lower(get(second + L"monitor"));
                const bool same_monitor =
                    ma && mb && (lower(ma->device) == lower(mb->device) || EqualRect(&ma->bounds, &mb->bounds));
                if (same_selector || same_monitor)
                    issue(second + L"monitor",
                          roles[a] + L" and " + roles[b] +
                              L": exclusive fullscreen needs a separate monitor for each enabled output.");
            }
        }
    }
    return result;
}
std::vector<unsigned char> Model::serialize() const {
    if (loaded.exists && !dirty() && !duplicates_ && encoding_ != Encoding::Convert)
        return loaded.bytes;

    // Copy unchanged spans once. Append missing keys in schema order, before
    // the next section or at EOF, preserving the source's line endings.
    struct Edit {
        const Field* replacement = nullptr;
        std::wstring append;
    };
    std::map<size_t, Edit> edits;
    std::map<std::wstring, std::wstring> missing;
    std::vector<std::wstring> sections;
    for (const auto& [ordinal, id] : pending_) {
        const auto& f = fields.at(id);
        if (loaded.exists && f.original) {
            edits[f.begin].replacement = &f;
            continue;
        }
        const size_t end = section_ends_.at(f.spec.section);
        auto& block = end == std::wstring::npos ? missing[f.spec.section] : edits[end].append;
        if (end == std::wstring::npos && block.empty())
            sections.push_back(f.spec.section);
        block += f.spec.key + L"=" + *f.current + newline_;
    }
    for (const auto& name : sections)
        edits[text_.size()].append += L"[" + name + L"]" + newline_ + missing.at(name);

    std::wstring text;
    size_t cursor = 0;
    for (const auto& [pos, edit] : edits) {
        text.append(text_, cursor, pos - cursor);
        cursor = pos;
        if (const auto* f = edit.replacement) {
            text += *f->current;
            cursor = f->end;
        }
        if (!edit.append.empty() && !text.empty() && text.back() != L'\r' && text.back() != L'\n')
            text += newline_;
        text += edit.append;
    }
    text.append(text_, cursor);
    if (encoding_ != Encoding::Ansi)
        return utf16(text);
    BOOL replacement = FALSE;
    int size = WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, text.data(), int(text.size()), nullptr, 0, nullptr,
                                   &replacement);
    // UTF-8 system ACP does not accept these flags or lpUsedDefaultChar.
    if (GetACP() == CP_UTF8) {
        size = WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0, nullptr, nullptr);
        replacement = FALSE;
    }
    if ((!size && !text.empty()) || replacement)
        return utf16(text);
    std::vector<unsigned char> bytes(size);
    WideCharToMultiByte(CP_ACP, GetACP() == CP_UTF8 ? 0 : WC_NO_BEST_FIT_CHARS, text.data(), int(text.size()),
                        reinterpret_cast<char*>(bytes.data()), size, nullptr,
                        GetACP() == CP_UTF8 ? nullptr : &replacement);
    return bytes;
}
void Model::save() {
    for (const auto& issue : validate())
        if (issue.error)
            throw std::runtime_error("Correct the invalid settings before saving.");
    atomic_save(path, loaded, serialize());
    *this = open(path);
}
std::wstring Monitor::selector() const {
    return target.empty() ? device : target;
}
const Monitor* match_monitor(const std::vector<Monitor>& list, const std::wstring& selector) {
    for (const auto& m : list)
        if ((lower(selector) == L"primary" && m.primary) || lower(selector) == lower(m.device) ||
            (!m.target.empty() && lower(selector) == lower(m.target)))
            return &m;
    return nullptr;
}
std::vector<Monitor> monitors() {
    std::vector<Monitor> result;
    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR handle, HDC, LPRECT, LPARAM data) -> BOOL {
            MONITORINFOEXW info{};
            info.cbSize = sizeof(info);
            if (!GetMonitorInfoW(handle, &info))
                return TRUE;
            Monitor m{info.szDevice, L"", info.szDevice, info.rcMonitor, (info.dwFlags & MONITORINFOF_PRIMARY) != 0};
            DISPLAY_DEVICEW device{};
            device.cb = sizeof(device);
            if (EnumDisplayDevicesW(info.szDevice, 0, &device, EDD_GET_DEVICE_INTERFACE_NAME)) {
                m.target = device.DeviceID;
                m.name = device.DeviceString;
            }
            reinterpret_cast<std::vector<Monitor>*>(data)->push_back(m);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&result));
    std::sort(result.begin(), result.end(), [](const auto& a, const auto& b) { return a.device < b.device; });
    return result;
}
std::vector<std::wstring> environment_overrides() {
    std::vector<std::wstring> result;
    auto block = GetEnvironmentStringsW();
    if (!block)
        return result;
    for (auto p = block; *p; p += wcslen(p) + 1)
        if (lower(p).starts_with(L"gdmod_"))
            result.emplace_back(p);
    FreeEnvironmentStringsW(block);
    return result;
}
} // namespace editor
