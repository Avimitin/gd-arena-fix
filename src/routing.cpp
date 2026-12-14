#include "routing.h"
#include "mod.h"
#include "routing_exclusive.h"
#include "routing_input.h"
#include "routing_present.h"
#include <commctrl.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <map>
#include <memory>
#include <mutex>
#include <windowsx.h>

#define WHEN(c, ...) ((void)((c) && ((__VA_ARGS__), 1)))
#define FN(sig, ...)                                                                                                   \
    sig {                                                                                                              \
        __VA_ARGS__;                                                                                                   \
    }
#define HK(name, sig, ...) constexpr auto name = +[] sig { __VA_ARGS__; }

namespace gd::routing {
namespace {
namespace L = target::layout::routing;
uintptr_t literal_va = 0, topology_return_va = 0, style_return_va = 0;
bool bootstrap_configured = false;
struct {
    std::mutex lock;
    Config config;
    bool requested = false;
    std::string error;
} cfg_state;

FN(bool fail_msg(std::string& err, std::string msg), err = std::move(msg); return false)
FN(std::wstring trim(const std::wstring& s), const auto a = s.find_first_not_of(L" \t\r\n");
   return a == s.npos ? std::wstring{} : s.substr(a, s.find_last_not_of(L" \t\r\n") - a + 1))
struct CaseInsensitive {
    FN(bool operator()(const std::wstring& a, const std::wstring& b) const, return _wcsicmp(a.c_str(), b.c_str()) < 0)
};
using Section = std::map<std::wstring, std::wstring, CaseInsensitive>;

FN(
    bool read_section(const wchar_t* path, const wchar_t* sec, Section& out, std::string& err), out.clear();
    std::vector<wchar_t> buf(4096); DWORD n = 0;
    for (unsigned a = 0;
         a < 4 && (n = GetPrivateProfileSectionW(sec, buf.data(), DWORD(buf.size()), path)) + 2 >= buf.size(); ++a)
        buf.resize(buf.size() * 4);
    if (n + 2 >= buf.size()) return fail_msg(err, "profile section is too large");
    for (const wchar_t* cur = n ? buf.data() : L""; *cur;) {
        std::wstring entry = cur;
        cur += entry.size() + 1;
        const auto eq = entry.find(L'=');
        if (eq == entry.npos)
            return fail_msg(err, "profile section contains a line without '='");
        std::wstring k = trim(entry.substr(0, eq)), v = trim(entry.substr(eq + 1));
        if (k.empty())
            return fail_msg(err, "profile section contains an empty key");
        if (!out.emplace(k, std::move(v)).second) {
            std::string narrow;
            for (wchar_t c : k)
                narrow.push_back(c < 128 ? char(c) : '?');
            return fail_msg(err, "duplicate profile key " + narrow);
        }
    } return true)
FN(
    bool lookup(const wchar_t* sec, const Section& vals, const wchar_t* key, std::wstring& val, bool& pres,
                std::string& err),
    pres = false;
    static constexpr const wchar_t* tbl[]{L"outputs", L"Outputs", L"output.main", L"OutputMain", L"output.left",
                                          L"OutputLeft", L"output.right", L"OutputRight", L"output.touch",
                                          L"OutputTouch"};
    const wchar_t* pfx = nullptr;
    for (size_t i = 0; i < std::size(tbl); i += 2) pfx = !wcscmp(sec, tbl[i]) ? tbl[i + 1] : pfx; if (pfx) {
        wchar_t env[128];
        swprintf_s(env, L"GDMOD_%s_%s", pfx, key);
        if (const DWORD req = GetEnvironmentVariableW(env, nullptr, 0)) {
            std::vector<wchar_t> buf(req);
            const DWORD w = GetEnvironmentVariableW(env, buf.data(), req);
            return (w >= req || (!w && req > 1)) ? fail_msg(err, "environment value cannot be read")
                                                 : (val.assign(buf.data(), w), pres = true);
        }
    } const auto it = vals.find(key);
    WHEN(it != vals.end(), (val = it->second, pres = true)); return true)
FN(bool parse_bool(const std::wstring& s, bool& v, std::string_view nm, std::string& err),
   return (s == L"0" || s == L"1")
              ? (v = (s == L"1"), true)
              : fail_msg(err, std::string(nm) + (s.empty() ? " is empty; expected 0 or 1" : " must be exactly 0 or 1")))
template <bool Sgn, class T>
FN(
    bool parse_int(const std::wstring& s, int64_t lo, int64_t hi, T& v, std::string_view nm, std::string& err),
    const size_t i0 = (Sgn && !s.empty() && (s[0] == L'+' || s[0] == L'-')) ? 1 : 0;
    auto bad =
        [&] {
            return fail_msg(err, std::string(nm) + (Sgn ? " is not a signed decimal integer"
                                                        : " is not an unsigned decimal integer"));
        };
    if (s.empty() || s.size() > (Sgn ? 11u : 10u) || i0 == s.size()) return bad(); uint64_t r = 0;
    for (size_t i = i0; i < s.size(); ++i) if (s[i] < L'0' || s[i] > L'9') return bad();
    else if ((r = r * 10 + unsigned(s[i] - L'0')) > (Sgn ? 0x7fffffffULL : 0xffffffffULL)) return fail_msg(
        err, std::string(nm) + (Sgn ? " overflows a 32-bit signed integer" : " overflows a 32-bit unsigned integer"));
    const int64_t val = (Sgn && s[0] == L'-') ? -int64_t(r) : int64_t(r);
    return (val<lo || val> hi) ? fail_msg(err, std::string(nm) + " is out of range") : (v = T(val), true))
FN(const MonitorInfo* primary_monitor(const std::vector<MonitorInfo>& ms),
   for (const auto& m : ms) if (m.primary) return &m;
   return ms.empty() ? nullptr : &ms.front())
    FN(
        const MonitorInfo* match_monitor(const std::wstring& sel, const std::vector<MonitorInfo>& ms),
        const auto k = classify_selector(sel);
        if (k == SelectorKind::Primary) return primary_monitor(ms); for (const auto& m : ms) {
            const auto& id = k == SelectorKind::Device ? m.device : m.target;
            if ((k == SelectorKind::Device || k == SelectorKind::Target) && !id.empty() &&
                !_wcsicmp(id.c_str(), sel.c_str()))
                return &m;
        } return nullptr)
        FN(void add_log(Resolution& out, const char* fmt, ...), char text[512]; va_list args; va_start(args, fmt);
           vsnprintf_s(text, sizeof(text), _TRUNCATE, fmt, args); va_end(args); out.log.emplace_back(text))
            FN(
                auto set_dpi_context(), using Fn = void*(WINAPI*)(void*);
                static Fn fn =
                    [] {
                        HMODULE u = GetModuleHandleW(L"user32.dll");
                        return u ? reinterpret_cast<Fn>(GetProcAddress(u, "SetThreadDpiAwarenessContext")) : nullptr;
                    }();
                return fn)
} // namespace

FN(bool image_contains(const void* ptr), auto* base = reinterpret_cast<const uint8_t*>(game);
   auto* dos = base ? reinterpret_cast<const IMAGE_DOS_HEADER*>(base) : nullptr;
   if (!ptr || !dos || dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
   auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
   const auto a = reinterpret_cast<uintptr_t>(ptr), s = reinterpret_cast<uintptr_t>(base);
   return nt->Signature == IMAGE_NT_SIGNATURE && a >= s && a < s + nt->OptionalHeader.SizeOfImage)
FN(void configure_window_option(uintptr_t l, uintptr_t tr, uintptr_t sr), literal_va = l, topology_return_va = tr,
   style_return_va = sr, bootstrap_configured = true)
FN(void clear_window_option(), literal_va = topology_return_va = style_return_va = 0, bootstrap_configured = false)
FN(bool window_option_configured(), return bootstrap_configured)
FN(bool authorize_window_option(const void* name, uintptr_t ret),
   return bootstrap_configured && game && name == at(literal_va) &&
          (ret == reinterpret_cast<uintptr_t>(at(topology_return_va)) ||
           ret == reinterpret_cast<uintptr_t>(at(style_return_va))))
FN(const char* role_name(Role r), static constexpr const char* n[]{"main", "left", "right", "touch"};
   return unsigned(r) < 4 ? n[unsigned(r)] : "unknown")
FN(const wchar_t* role_section(Role r),
   static constexpr const wchar_t* s[]{L"output.main", L"output.left", L"output.right", L"output.touch"};
   return unsigned(r) < 4 ? s[unsigned(r)] : L"output.main")
FN(
    SelectorKind classify_selector(const std::wstring& s),
    if (!_wcsicmp(s.c_str(), L"primary")) return SelectorKind::Primary;
    if (s.size() > 11 && !_wcsnicmp(s.c_str(), L"\\\\.\\DISPLAY", 11)) {
        for (size_t i = 11; i < s.size(); ++i)
            if ((s.size() == 12 && s[11] == L'0') || s[i] < L'0' || s[i] > L'9')
                return SelectorKind::Invalid;
        return SelectorKind::Device;
    } return (s.size() > 4 && !wcsncmp(s.c_str(), L"\\\\?\\", 4))
        ? SelectorKind::Target
        : SelectorKind::Invalid)
FN(
    bool parse_config(const wchar_t* ini_path, Config& out, std::string& err), out = Config{}; err.clear();
    Section outputs; std::wstring text; bool pres = false;
    auto opt_b =
        [&](const wchar_t* sec, const Section& m, const wchar_t* k, bool& dst, std::string_view nm) {
            return lookup(sec, m, k, text, pres, err) && (!pres || parse_bool(text, dst, nm, err));
        };
    auto opt_i =
        [&]<bool Sgn>(const wchar_t* sec, const Section& m, const wchar_t* k, int64_t lo, int64_t hi, auto& dst,
                      std::string_view nm) {
            return lookup(sec, m, k, text, pres, err) && (!pres || parse_int<Sgn>(text, lo, hi, dst, nm, err));
        };
    if (!read_section(ini_path, L"outputs", outputs, err) ||
        !opt_b(L"outputs", outputs, L"Enabled", out.enabled, "outputs.Enabled")) return false;
    if (!out.enabled) return true;
    if (!opt_b(L"outputs", outputs, L"CustomRouting", out.custom_routing, "outputs.CustomRouting")) return false;
    if (!out.custom_routing) return true;
    if (!opt_b(L"outputs", outputs, L"ForceResultLive2D", out.force_result_live2d, "outputs.ForceResultLive2D") ||
        !lookup(L"outputs", outputs, L"MissingMonitor", text, pres, err)) return false;
    if (pres && (text.empty() ||
                 ((_wcsicmp(text.c_str(), L"disable") && _wcsicmp(text.c_str(), L"primary")) ||
                  !(out.missing_monitor_primary = !_wcsicmp(text.c_str(), L"primary"),
                    true)))) return fail_msg(err, text.empty()
                                                      ? "outputs.MissingMonitor is empty; expected disable or primary"
                                                      : "outputs.MissingMonitor must be disable or primary");
    for (unsigned idx = 0; idx < role_count; ++idx) {
        const auto role = Role(idx);
        auto& rt = out.routes[idx];
        const wchar_t* sec = role_section(role);
        auto nm = [role](const char* k) { return std::string(role_name(role)) + "." + k; };
        Section vals;
        if (!read_section(ini_path, sec, vals, err) || !opt_b(sec, vals, L"Enabled", rt.enabled, nm("Enabled")))
            return false;
        if (!rt.enabled)
            continue;
        if (!lookup(sec, vals, L"Mode", text, pres, err))
            return false;
        if (pres && (!_wcsicmp(text.c_str(), L"exclusive") ? (rt.mode = OutputMode::Exclusive, false)
                                                           : _wcsicmp(text.c_str(), L"borderless") != 0))
            return fail_msg(err, nm("Mode") + " must be borderless or exclusive");
        if ((rt.mode == OutputMode::Exclusive &&
             !opt_i.operator()<false>(sec, vals, L"Refresh", 0, 1000, rt.refresh, nm("Refresh"))) ||
            !lookup(sec, vals, L"Monitor", rt.monitor, pres, err))
            return false;
        if (!pres || rt.monitor.empty() || classify_selector(rt.monitor) == SelectorKind::Invalid)
            return fail_msg(err, !pres ? nm("Monitor") + " is missing"
                                 : rt.monitor.empty()
                                     ? nm("Monitor") + " is empty"
                                     : nm("Monitor") + " must be primary, \\\\.\\DISPLAYn or a display interface path");
        if (!opt_i.operator()<true>(sec, vals, L"X", -65536, 65536, rt.x, nm("X")) ||
            !opt_i.operator()<true>(sec, vals, L"Y", -65536, 65536, rt.y, nm("Y")))
            return false;
        if (rt.mode == OutputMode::Exclusive && (rt.x || rt.y))
            return fail_msg(err, nm("X/Y") + " must be zero for exclusive fullscreen");
        if (!opt_i.operator()<false>(sec, vals, L"Width", 0, 16384, rt.width, nm("Width")) ||
            !opt_i.operator()<false>(sec, vals, L"Height", 0, 16384, rt.height, nm("Height")))
            return false;
        if ((rt.width == 0) != (rt.height == 0))
            return fail_msg(err, nm("Width") + "/" + nm("Height") + " must both be zero or both be positive");
        if (!lookup(sec, vals, L"Fit", text, pres, err))
            return false;
        if (pres && ((!_wcsicmp(text.c_str(), L"contain") || !_wcsicmp(text.c_str(), L"stretch"))
                         ? (rt.stretch = !_wcsicmp(text.c_str(), L"stretch"), false)
                         : true))
            return fail_msg(err, nm("Fit") + " must be contain or stretch");
        if ((role == Role::Left || role == Role::Right) &&
            !opt_b(sec, vals, L"RenderLive2D", rt.render_live2d, nm("RenderLive2D")))
            return false;
    } return true)
FN(
    bool load(const wchar_t* ini_path), Config parsed; std::string err;
    const bool ok = parse_config(ini_path, parsed, err); {
        std::lock_guard<std::mutex> g(cfg_state.lock);
        cfg_state.requested = ok && parsed.enabled && parsed.custom_routing;
        cfg_state.config = ok ? parsed : Config{}, cfg_state.error = ok ? std::string() : err;
    } if (!ok) return log("ERROR: output routing configuration rejected: %s", err.c_str()),
                                                         false;
    if (!parsed.enabled) return log("Plugin disabled: Spice2x manages output"), true;
    log("Output managed by %s", parsed.custom_routing ? "GD Arena Fix" : "Spice2x");
    for (unsigned idx = 0; parsed.custom_routing && idx < role_count; ++idx) {
        const auto& r = parsed.routes[idx];
        WHEN(r.enabled,
             log("Output route %s: monitor=%ls x=%d y=%d size=%ux%u fit=%s render_live2d=%d mode=%s refresh=%u",
                 role_name(Role(idx)), r.monitor.c_str(), r.x, r.y, r.width, r.height,
                 r.stretch ? "stretch" : "contain", r.render_live2d ? 1 : 0,
                 r.mode == OutputMode::Exclusive ? "exclusive" : "borderless", r.refresh));
    } return true)
FN(const Config& config(), return cfg_state.config)
FN(bool requested(), return cfg_state.requested)
FN(const std::string& last_error(), return cfg_state.error)
FN(bool suppress_live2d_draw(Role role),
   if ((role != Role::Left && role != Role::Right) || !cfg_state.requested) return false;
   const auto& r = cfg_state.config.routes[unsigned(role)];
   return r.enabled ? !r.render_live2d : !(role == Role::Left && cfg_state.config.force_result_live2d))
FN(bool characters_shown(Role role), return !suppress_live2d_draw(role))
FN(bool suppress_side_compositing(Role role), return (role == Role::Left || role == Role::Right) &&
                                                     cfg_state.requested &&
                                                     !cfg_state.config.routes[unsigned(role)].enabled)
FN(ScopedDpiAwareness::ScopedDpiAwareness(), const auto fn = set_dpi_context();
   previous_ = fn ? fn(reinterpret_cast<void*>(intptr_t(-4))) : nullptr)
FN(ScopedDpiAwareness::~ScopedDpiAwareness(), const auto fn = previous_ ? set_dpi_context() : nullptr;
   WHEN(fn, fn(previous_)))
FN(
    std::vector<MonitorInfo> enumerate_monitors(), const ScopedDpiAwareness dpi; std::vector<MonitorInfo> monitors;
    DISPLAY_DEVICEW ad{sizeof(ad)}, tgt{sizeof(tgt)};
    for (DWORD idx = 0; EnumDisplayDevicesW(nullptr, idx, &ad, 0); ++idx, ad = {sizeof(ad)}) {
        DEVMODEW m{};
        m.dmSize = sizeof(m), tgt = {sizeof(tgt)};
        WHEN((ad.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP) &&
                 !(ad.StateFlags & DISPLAY_DEVICE_MIRRORING_DRIVER) &&
                 EnumDisplaySettingsExW(ad.DeviceName, ENUM_CURRENT_SETTINGS, &m, 0),
             monitors.push_back(
                 {ad.DeviceName,
                  EnumDisplayDevicesW(ad.DeviceName, 0, &tgt, EDD_GET_DEVICE_INTERFACE_NAME) ? tgt.DeviceID : L"",
                  {m.dmPosition.x, m.dmPosition.y, m.dmPosition.x + LONG(m.dmPelsWidth),
                   m.dmPosition.y + LONG(m.dmPelsHeight)},
                  (ad.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE) != 0}));
    } return monitors)
FN(std::wstring inventory_signature(const std::vector<MonitorInfo>& ms), std::wstring sig;
   for (const auto& m : ms) sig += m.device + L"|" + m.target + L"|" + std::to_wstring(m.desktop.left) + L"," +
                                   std::to_wstring(m.desktop.top) + L"," + std::to_wstring(m.desktop.right) + L"," +
                                   std::to_wstring(m.desktop.bottom) + L"|" + (m.primary ? L"1;" : L"0;");
   return sig)
FN(bool place_route(const MonitorInfo& m, const RouteConfig& r, Placement& p, RouteIssue& issue), p = Placement{};
   issue = RouteIssue::None;
   const int64_t mw = int64_t(m.desktop.right) - m.desktop.left, mh = int64_t(m.desktop.bottom) - m.desktop.top;
   const int64_t w = r.width ? int64_t(r.width) : mw, h = r.height ? int64_t(r.height) : mh;
   const int64_t l = int64_t(m.desktop.left) + r.x, t = int64_t(m.desktop.top) + r.y, lim = 0x7fffffffLL;
   return (w <= 0 || h <= 0 || w > 16384 || h > 16384 || l < -lim || l > lim || t < -lim || t > lim || l + w > lim ||
           t + h > lim)
              ? (issue = RouteIssue::DestinationOverflow, false)
              : (p = {{LONG(l), LONG(t), LONG(l + w), LONG(t + h)}, {}, r.stretch, r.mode, r.refresh}, true))
FN(
    void resolve(const Config& cfg, const std::vector<MonitorInfo>& ms, Resolution& out), out = Resolution{};
    if (!cfg.enabled || !cfg.custom_routing) return;
    for (const auto& m : ms) add_log(out, "Monitor %ls target=%ls desktop=%ld,%ld-%ld,%ld primary=%d", m.device.c_str(),
                                     m.target.empty() ? L"<none>" : m.target.c_str(), m.desktop.left, m.desktop.top,
                                     m.desktop.right, m.desktop.bottom, int(m.primary));
    for (unsigned idx = 0; idx < role_count; ++idx) {
        const auto role = Role(idx);
        const auto& rt = cfg.routes[idx];
        if (!rt.enabled)
            continue;
        const MonitorInfo* m = match_monitor(rt.monitor, ms);
        if (!m && classify_selector(rt.monitor) == SelectorKind::Invalid) {
            out.issues[idx] = RouteIssue::SelectorInvalid,
            add_log(out, "%s: selector is invalid; the route stays off", role_name(role));
            continue;
        }
        WHEN(!m && cfg.missing_monitor_primary,
             (m = primary_monitor(ms), out.issues[idx] = RouteIssue::PrimaryFallback,
              WHEN(m, add_log(out, "%s: monitor %ls is missing; using primary %ls", role_name(role), rt.monitor.c_str(),
                              m->device.c_str()))));
        if (!m) {
            out.issues[idx] = RouteIssue::MonitorMissing,
            add_log(out, "%s: monitor %ls is missing; the route stays off", role_name(role), rt.monitor.c_str());
            continue;
        }
        Placement pl;
        RouteIssue issue = RouteIssue::None;
        if (!place_route(*m, rt, pl, issue)) {
            out.issues[idx] = issue,
            add_log(out, "%s: destination rectangle is not representable; the route stays off", role_name(role));
            continue;
        }
        out.monitor[idx] = *m, out.has_monitor[idx] = out.routed[idx] = true, out.placement[idx] = pl;
        add_log(out, "%s: %ls (%ld,%ld-%ld,%ld) -> destination %ld,%ld-%ld,%ld fit=%s", role_name(role),
                m->device.c_str(), m->desktop.left, m->desktop.top, m->desktop.right, m->desktop.bottom,
                pl.destination.left, pl.destination.top, pl.destination.right, pl.destination.bottom,
                rt.stretch ? "stretch" : "contain");
    } std::array<bool, role_count>
        conflicts{};
    for (unsigned a = 0; a < role_count; ++a) for (unsigned b = a + 1; out.routed[a] && b < role_count;
                                                   ++b) if (out.routed[b] && out.has_monitor[b]) {
        const bool same_dev = !_wcsicmp(out.monitor[a].device.c_str(), out.monitor[b].device.c_str()),
                   same_surf = EqualRect(&out.monitor[a].desktop, &out.monitor[b].desktop) != FALSE;
        WHEN((same_dev || same_surf) &&
                 (out.placement[a].mode == OutputMode::Exclusive || out.placement[b].mode == OutputMode::Exclusive),
             (conflicts[a] = conflicts[b] = true,
              add_log(out, "%s and %s conflict: an exclusive output needs its own monitor; both routes stay off",
                      role_name(Role(a)), role_name(Role(b)))));
        WHEN(!same_dev && same_surf,
             (out.issues[b] = RouteIssue::CloneSharedDesktop,
              add_log(out, "%s and %s share desktop %ld,%ld-%ld,%ld; cloned monitors show one surface",
                      role_name(Role(a)), role_name(Role(b)), out.monitor[a].desktop.left, out.monitor[a].desktop.top,
                      out.monitor[a].desktop.right, out.monitor[a].desktop.bottom)));
    } for (unsigned i = 0; i < role_count; ++i)
        WHEN(conflicts[i], (out.routed[i] = false, out.issues[i] = RouteIssue::ExclusiveConflict)))
FN(RECT content_rect(unsigned dw, unsigned dh, unsigned sw, unsigned sh, bool stretch),
   if (!dw || !dh || stretch || !sw || !sh) return {0, 0, LONG(dw&& dh ? dw : 0), LONG(dw&& dh ? dh : 0)};
   const bool fit_w = uint64_t(dw) * sh <= uint64_t(dh) * sw;
   const unsigned w = std::clamp(fit_w ? dw : unsigned((uint64_t(sw) * dh * 2 + sh) / (uint64_t(sh) * 2)), 1u, dw),
   h = std::clamp(fit_w ? unsigned((uint64_t(sh) * dw * 2 + sw) / (uint64_t(sw) * 2)) : dh, 1u, dh);
   const LONG l = (LONG(dw) - LONG(w)) / 2, t = (LONG(dh) - LONG(h)) / 2; return {l, t, l + LONG(w), t + LONG(h)})
FN(bool map_pointer(const RECT& c, unsigned nw, unsigned nh, POINT pt, POINT& nat),
   const int64_t w = int64_t(c.right) - c.left, h = int64_t(c.bottom) - c.top;
   return nw && nh && w > 0 && h > 0 && pt.x >= c.left && pt.x < c.right && pt.y >= c.top && pt.y < c.bottom &&
          (nat = {LONG(std::clamp((int64_t(pt.x - c.left) * nw) / w, 0LL, int64_t(nw) - 1)),
                  LONG(std::clamp((int64_t(pt.y - c.top) * nh) / h, 0LL, int64_t(nh) - 1))},
           true))

namespace {
constexpr wchar_t window_class[] = L"GdArenaFixOutput";
struct InputContext {
    WindowTarget target;
    TouchTracker tracker;
    bool borrowed = false, registered_touch = false;
};
std::mutex contexts_lock;
std::map<HWND, std::shared_ptr<InputContext>> contexts;
NativeInputHandler override_handler = nullptr;
PromotionDetector promotion_override = nullptr;
HWND bridge = nullptr, game_hwnd = nullptr;

LRESULT CALLBACK output_window_proc(HWND, UINT, WPARAM, LPARAM);
FN(std::shared_ptr<InputContext> find_context(HWND w), std::lock_guard<std::mutex> g(contexts_lock);
   const auto it = contexts.find(w); return it == contexts.end() ? nullptr : it->second)
FN(
    bool handle_touch(HWND w, const std::shared_ptr<InputContext>& ctx, WPARAM wp, LPARAM lp),
    const unsigned cnt = LOWORD(wp);
    HTOUCHINPUT h = reinterpret_cast<HTOUCHINPUT>(lp); struct Closer {
        HTOUCHINPUT h;
        FN(~Closer(), WHEN(h, CloseTouchInputHandle(h)))
    } closer{h};
    if (!cnt) return true; std::array<TOUCHINPUT, 16> stk{}; std::vector<TOUCHINPUT> heap; TOUCHINPUT* in = stk.data();
    if (cnt > stk.size()) try { heap.resize(cnt), in = heap.data(); } catch (...) {
        return false;
    } if (!GetTouchInputInfo(h, cnt, in, sizeof(TOUCHINPUT))) return false;
    unsigned contact = ctx->tracker.tracking_touch() ? ctx->tracker.contact() : UINT_MAX;
    for (unsigned i = 0; contact == UINT_MAX && i < cnt; ++i) contact = (in[i].dwFlags & TOUCHEVENTF_DOWN) ? in[i].dwID
                                                                                                           : contact;
    for (unsigned i = 0; contact != UINT_MAX && i < cnt; ++i) if (in[i].dwID == contact) {
        POINT pt{in[i].x / 100, in[i].y / 100};
        WHEN(ScreenToClient(w, &pt) && ctx->target.selection,
             send_native_pointer((in[i].dwFlags & TOUCHEVENTF_DOWN)   ? ctx->tracker.touch_down(contact, pt)
                                 : (in[i].dwFlags & TOUCHEVENTF_UP)   ? ctx->tracker.touch_up(contact, pt)
                                 : (in[i].dwFlags & TOUCHEVENTF_MOVE) ? ctx->tracker.touch_move(contact, pt)
                                                                      : InputUpdate{}));
        break;
    } return true)
FN(bool register_class(), static bool reg = false; WNDCLASSEXW d{.cbSize = sizeof(d),
                                                                 .style = CS_CLASSDC,
                                                                 .lpfnWndProc = output_window_proc,
                                                                 .hInstance = GetModuleHandleW(nullptr),
                                                                 .hCursor = LoadCursorA(nullptr, IDC_ARROW),
                                                                 .lpszClassName = window_class};
   return reg || ((RegisterClassExW(&d) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS) && (reg = true)))
FN(
    LRESULT CALLBACK output_window_proc(HWND w, UINT m, WPARAM wp, LPARAM lp),
    try {
        const auto ctx = find_context(w);
        const bool sel = ctx && ctx->target.selection;
        if (m == WM_TOUCH)
            return sel ? (void)handle_touch(w, ctx, wp, lp)
                       : (void)CloseTouchInputHandle(reinterpret_cast<HTOUCHINPUT>(lp)),
                   0;
        if (m == WM_LBUTTONDOWN || m == WM_LBUTTONDBLCLK || m == WM_LBUTTONUP || m == WM_MOUSEMOVE) {
            const bool dn = m == WM_LBUTTONDOWN || m == WM_LBUTTONDBLCLK;
            WHEN(sel && !mouse_message_promoted(),
                 (WHEN(dn, SetCapture(w)),
                  send_native_pointer(ctx->tracker.mouse(dn, m == WM_LBUTTONUP, m == WM_MOUSEMOVE,
                                                         {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)})),
                  WHEN(m == WM_LBUTTONUP, ReleaseCapture())));
            return 0;
        }
        if (m == WM_CAPTURECHANGED || m == WM_CANCELMODE)
            return WHEN(sel && (m == WM_CANCELMODE || GetCapture() != w), send_native_pointer(ctx->tracker.cancel())),
                   0;
        if (m == WM_ACTIVATE || m == WM_ACTIVATEAPP || m == WM_KILLFOCUS)
            return WHEN(m == WM_KILLFOCUS || (m == WM_ACTIVATE ? LOWORD(wp) == WA_INACTIVE : !wp),
                        cancel_all_selection()),
                   0;
        if (m == WM_KEYDOWN || m == WM_KEYUP || m == WM_SYSKEYDOWN || m == WM_SYSKEYUP || m == WM_CHAR ||
            m == WM_SYSCHAR || m == WM_CLOSE) {
            const HWND tgt = game_window();
            return WHEN(tgt, PostMessageW(tgt, m, m == WM_CLOSE ? 0 : wp, m == WM_CLOSE ? 0 : lp)), 0;
        }
        if (m == WM_DISPLAYCHANGE || m == WM_DPICHANGED)
            return notify_display_change(), 0;
        if (m == WM_DESTROY)
            return WHEN(ctx, (WHEN(sel, send_native_pointer(ctx->tracker.cancel())), detach_window(w))), 0;
        if (m == WM_PAINT) {
            PAINTSTRUCT ps{};
            return BeginPaint(w, &ps), EndPaint(w, &ps), 0;
        }
        return m == WM_ERASEBKGND ? 1 : m == WM_NCHITTEST ? HTCLIENT : DefWindowProcW(w, m, wp, lp);
    } catch (...) { return m == WM_TOUCH ? 0 : DefWindowProcW(w, m, wp, lp); })
FN(LRESULT CALLBACK native_output_proc(HWND w, UINT m, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR),
   if (selection_message(m)) return output_window_proc(w, m, wp, lp);
   (m == WM_CAPTURECHANGED || m == WM_CANCELMODE || m == WM_KILLFOCUS || m == WM_ACTIVATE || m == WM_ACTIVATEAPP ||
    m == WM_DISPLAYCHANGE || m == WM_DPICHANGED)
       ? (void)output_window_proc(w, m, wp, lp)
       : WHEN(m == WM_NCDESTROY,
              (RemoveWindowSubclass(w, native_output_proc, id), output_window_proc(w, WM_DESTROY, 0, 0)));
   return DefSubclassProc(w, m, wp, lp))
FN(
    bool attach_impl(HWND w, const WindowTarget& tgt, bool borrowed), if (!w) return false;
    auto ctx = std::make_shared<InputContext>(); ctx->borrowed = borrowed; ctx->target = tgt;
    ctx->tracker.configure(tgt.content, tgt.native_width, tgt.native_height); {
        std::lock_guard<std::mutex> g(contexts_lock);
        if (!contexts.emplace(w, ctx).second)
            return false;
    } if (borrowed && !SetWindowSubclass(w, native_output_proc, 1, 0)) return detach_window(w),
                                                                              false;
    WHEN(tgt.selection && !IsTouchWindow(w, nullptr), ctx->registered_touch = RegisterTouchWindow(w, 0) != FALSE);
    return true)
} // namespace

FN(void send_native_pointer(const InputUpdate& u), if (u.event == InputEvent::None) return;
   const ScopedDpiAwareness dpi; HWND tgt = input_bridge_window(); RECT cl{};
   auto h = (tgt && GetClientRect(tgt, &cl)) ? native_input_handler() : nullptr;
   WHEN(h,
        h(tgt,
          u.event == InputEvent::Down   ? WM_LBUTTONDOWN
          : u.event == InputEvent::Move ? WM_MOUSEMOVE
                                        : WM_LBUTTONUP,
          u.event == InputEvent::Up ? 0 : MK_LBUTTON,
          MAKELPARAM(std::clamp<LONG>(u.native.x, 0, cl.right - 1), std::clamp<LONG>(u.native.y, 0, cl.bottom - 1)))))
FN(InputUpdate TouchTracker::map(POINT pt, bool clamp) const, POINT nat{};
   if (map_pointer(content_, native_width_, native_height_, pt, nat)) return {InputEvent::Move, nat};
   if (!clamp || content_.right <= content_.left || content_.bottom <= content_.top) return {};
   POINT b{std::clamp<LONG>(pt.x, content_.left, content_.right - 1),
           std::clamp<LONG>(pt.y, content_.top, content_.bottom - 1)};
   return map_pointer(content_, native_width_, native_height_, b, nat) ? InputUpdate{InputEvent::Move, nat}
                                                                       : InputUpdate{})
FN(
    InputUpdate TouchTracker::update(InputEvent ev, POINT pt, bool touch, unsigned contact),
    if (ev == InputEvent::Down) {
        const auto m = pressed_ ? InputUpdate{} : map(pt, false);
        return m.event != InputEvent::Move ? InputUpdate{}
                                           : (pressed_ = true, touch_ = touch, contact_ = touch ? contact : contact_,
                                              InputUpdate{ev, last_ = m.native});
    } if (!pressed_ || touch != touch_ || (touch && contact != contact_)) return {};
    const auto m = map(pt, true);
    return ev == InputEvent::Up
               ? (pressed_ = touch_ = false, InputUpdate{ev, m.event == InputEvent::Move ? m.native : last_})
               : (WHEN(m.event == InputEvent::Move, last_ = m.native), m))
FN(void attach_window(HWND w, const WindowTarget& tgt), attach_impl(w, tgt, false))
FN(bool attach_native_window(HWND w, const WindowTarget& tgt),
   return GetWindowThreadProcessId(w, nullptr) == GetCurrentThreadId() && attach_impl(w, tgt, true))
FN(bool detach_native_window(HWND w), auto ctx = find_context(w);
   return ctx && ctx->borrowed &&
          (cancel_window(w), WHEN(GetCapture() == w, ReleaseCapture()),
           WHEN(ctx->registered_touch, UnregisterTouchWindow(w)), RemoveWindowSubclass(w, native_output_proc, 1),
           detach_window(w), true))
FN(
    void cancel_all_selection(), std::vector<std::pair<HWND, std::shared_ptr<InputContext>>> sel; {
        std::lock_guard<std::mutex> g(contexts_lock);
        for (const auto& e : contexts)
            WHEN(e.second && e.second->target.selection, sel.emplace_back(e.first, e.second));
    } for (const auto& e : sel) WHEN(owns_window(e.first), send_native_pointer(e.second->tracker.cancel())))
FN(void cancel_window(HWND w), const auto ctx = find_context(w);
   WHEN(ctx && ctx->target.selection, send_native_pointer(ctx->tracker.cancel())))
FN(void detach_window(HWND w), std::lock_guard<std::mutex> g(contexts_lock); contexts.erase(w))
FN(bool owns_window(HWND w), return find_context(w) != nullptr)
FN(
    void pump_window_messages(), const ScopedDpiAwareness dpi; std::array<HWND, 8> stk{}; size_t n = 0;
    std::vector<HWND> extra; {
        std::lock_guard<std::mutex> g(contexts_lock);
        for (const auto& e : contexts)
            WHEN(!e.second->borrowed, n < stk.size() ? (void)(stk[n++] = e.first) : extra.push_back(e.first));
    } MSG quit{};
    if (PeekMessageW(&quit, nullptr, WM_QUIT, WM_QUIT, PM_NOREMOVE)) return;
    auto pump =
        [](HWND w) {
            for (MSG m{}; PeekMessageW(&m, w, 0, 0, PM_REMOVE);) {
                if (m.message == WM_QUIT)
                    return PostQuitMessage(int(m.wParam)), false;
                TranslateMessage(&m), DispatchMessageW(&m);
            }
            return true;
        };
    for (size_t i = 0; i < n; ++i) if (!pump(stk[i])) return; for (HWND w : extra) if (!pump(w)) return)
FN(bool register_output_windows(), return register_class())
FN(void set_native_input_handler(NativeInputHandler h), override_handler = h)
FN(void set_promotion_detector(PromotionDetector d), promotion_override = d)
FN(bool promoted_touch_extra(LPARAM extra), return (static_cast<ULONG_PTR>(extra) & 0xFFFFFF80ULL) == 0xFF515780ULL)
FN(bool mouse_message_promoted(),
   return promotion_override ? promotion_override() : promoted_touch_extra(GetMessageExtraInfo()))
FN(NativeInputHandler native_input_handler(),
   return override_handler ? override_handler
          : game           ? reinterpret_cast<NativeInputHandler>(at(target::get().routing.input_wndproc.address))
                           : nullptr)
FN(void set_game_window(HWND w), game_hwnd = w)
FN(HWND game_window(), return game_hwnd)
FN(HWND input_bridge_window(), if (bridge && IsWindow(bridge)) return bridge; bridge = nullptr;
   if (!register_class()) return nullptr; const ScopedDpiAwareness dpi;
   bridge = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, window_class, L"GD routing input bridge", WS_POPUP, 0,
                            0, LONG(native_touch_width), LONG(native_touch_height), nullptr, nullptr,
                            GetModuleHandleW(nullptr), nullptr);
   RECT cl{};
   WHEN(bridge && (!GetClientRect(bridge, &cl) || cl.right != LONG(native_touch_width) ||
                   cl.bottom != LONG(native_touch_height)),
        SetWindowPos(bridge, nullptr, 0, 0, LONG(native_touch_width), LONG(native_touch_height), SWP_NOZORDER));
   return bridge)
FN(void ensure_input_bridge(), (void)input_bridge_window())
FN(bool selection_message(UINT m),
   return m == WM_MOUSEMOVE || m == WM_LBUTTONDOWN || m == WM_LBUTTONDBLCLK || m == WM_LBUTTONUP || m == WM_TOUCH)
FN(bool native_input_allowed(HWND w, UINT m), return !selection_message(m) || (w != nullptr && w == bridge))

namespace detail {
namespace {
FN(bool copy_surface_fitted(IDirect3DDevice9Ex* dev, IDirect3DSurface9* src, unsigned sw, unsigned sh,
                            IDirect3DSurface9* dst, unsigned dw, unsigned dh, const RECT& c, HRESULT& hr),
   const bool full = c.left <= 0 && c.top <= 0 && c.right >= LONG(dw) && c.bottom >= LONG(dh);
   hr = full ? D3D_OK : dev->ColorFill(dst, nullptr, D3DCOLOR_XRGB(0, 0, 0));
   return SUCCEEDED(hr) &&
          SUCCEEDED(hr = dev->StretchRect(src, nullptr, dst, &c,
                                          (c.right - c.left == LONG(sw) && c.bottom - c.top == LONG(sh))
                                              ? D3DTEXF_NONE
                                              : D3DTEXF_LINEAR)))
FN(bool exc_fail(HRESULT hr, const char* op, std::string& err), char buf[256];
   return FAILED(hr) && (sprintf_s(buf, "exclusive %s failed: %08lx", op, hr), err = buf, true))
FN(
    HRESULT finish_fence(IDirect3DQuery9* q, bool& pending), if (!pending) return S_OK;
    const ULONGLONG dl = GetTickCount64() + 50; HRESULT hr;
    for (unsigned s = 0; (hr = q->GetData(nullptr, 0, D3DGETDATA_FLUSH)) == S_FALSE;) {
        if (GetTickCount64() >= dl)
            return E_PENDING;
        ++s < 16 ? (void)SwitchToThread() : Sleep(1);
    } WHEN(hr == S_OK, pending = false);
    return hr)
} // namespace

FN(
    bool ExclusiveOutput::create(IDirect3DDevice9Ex* src, HWND w, HWND focus, const MonitorInfo& mon, unsigned width,
                                 unsigned height, unsigned refresh, bool cadence, std::string& err, bool allow_sharing),
    window_ = w;
    width_ = width; height_ = height; Ptr<IDirect3D9> base; Ptr<IDirect3D9Ex> fac;
    if (exc_fail(src->GetDirect3D(&base), "source factory", err) ||
        exc_fail(base.As(&fac), "native D3D9Ex factory", err)) return false;
    const auto modes = display::enumerate(fac.Get(), mon.device);
    if (modes.adapter == UINT_MAX) return fail_msg(err, "exclusive monitor has no native D3D9 adapter");
    const unsigned hz = refresh ? refresh : modes.desktop.RefreshRate;
    const auto* sel = modes.find(width, height, refresh); if (!sel) return fail_msg(
        err, (modes.complete ? "exclusive monitor does not support " : "could not verify exclusive mode ") +
                 std::to_string(width) + "x" + std::to_string(height) + " @ " + std::to_string(hz) + " Hz progressive");
    auto mode = *sel;
    D3DPRESENT_PARAMETERS pp{.BackBufferWidth = width,
                             .BackBufferHeight = height,
                             .BackBufferFormat = mode.Format,
                             .BackBufferCount = 1,
                             .SwapEffect = D3DSWAPEFFECT_DISCARD,
                             .hDeviceWindow = w,
                             .FullScreen_RefreshRateInHz = mode.RefreshRate,
                             .PresentationInterval = cadence ? D3DPRESENT_INTERVAL_ONE : D3DPRESENT_INTERVAL_IMMEDIATE};
    using Create = HRESULT(STDMETHODCALLTYPE*)(IDirect3D9Ex*, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS*,
                                               D3DDISPLAYMODEEX*, IDirect3DDevice9Ex**);
    D3DPRESENT_PARAMETERS actual{};
    if (exc_fail(reinterpret_cast<Create>(gd::original_method(fac.Get(), 20))(
                     fac.Get(), modes.adapter, D3DDEVTYPE_HAL, focus,
                     D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_MULTITHREADED | D3DCREATE_FPU_PRESERVE, &pp, &mode,
                     device_.GetAddressOf()),
                 "device creation", err) ||
        exc_fail(device_->GetSwapChain(0, &chain_), "implicit swapchain", err) ||
        exc_fail(chain_->GetPresentParameters(&actual), "presentation verification", err)) return false;
    if (actual.Windowed || actual.hDeviceWindow != w || actual.BackBufferWidth != width ||
        actual.BackBufferHeight != height ||
        actual.FullScreen_RefreshRateInHz !=
            mode.RefreshRate) return fail_msg(err, "exclusive device did not retain the requested fullscreen mode");
    HANDLE handle = nullptr;
    auto mk_rt =
        [&](IDirect3DDevice9Ex* d, auto& tex, HANDLE* h) {
            return d->CreateTexture(width, height, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &tex, h);
        };
    shared_ = allow_sharing && SUCCEEDED(mk_rt(src, producer_texture_, &handle)) && handle &&
              SUCCEEDED(mk_rt(device_.Get(), consumer_texture_, &handle));
    if (!shared_) {
        producer_texture_.Reset(), consumer_texture_.Reset();
        if (exc_fail(mk_rt(src, producer_texture_, nullptr), "producer texture", err) ||
            exc_fail(mk_rt(device_.Get(), consumer_texture_, nullptr), "consumer texture", err) ||
            exc_fail(src->CreateOffscreenPlainSurface(width, height, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &readback_,
                                                      nullptr),
                     "CPU readback", err) ||
            exc_fail(device_->CreateOffscreenPlainSurface(width, height, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &upload_,
                                                          nullptr),
                     "CPU upload", err))
            return false;
    } if (exc_fail(producer_texture_->GetSurfaceLevel(0, &producer_), "producer surface", err) ||
          exc_fail(consumer_texture_->GetSurfaceLevel(0, &consumer_), "consumer surface", err) ||
          exc_fail(src->CreateQuery(D3DQUERYTYPE_EVENT, &produced_), "producer fence", err) ||
          exc_fail(device_->CreateQuery(D3DQUERYTYPE_EVENT, &consumed_), "consumer fence", err)) return false;
    device_->SetMaximumFrameLatency(1);
    log("Exclusive output: %ls adapter=%u %ux%u @ %u Hz Windowed=0 transfer=%s", mon.device.c_str(), modes.adapter,
        width, height, hz, shared_ ? "shared GPU texture" : "CPU readback/upload (slower)");
    return true)
FN(
    HRESULT ExclusiveOutput::copy(IDirect3DDevice9Ex* src_dev, IDirect3DSurface9* src, const RECT& content),
    if (broken_) return D3DERR_DEVICELOST;
    HRESULT hr = observe(device_->CheckDeviceState(window_));
    if (hr != S_OK || (hr = observe(finish_fence(consumed_.Get(), consumer_pending_))) != S_OK ||
        (hr = observe(finish_fence(produced_.Get(), producer_pending_))) != S_OK) return hr;
    D3DSURFACE_DESC sd{}; src->GetDesc(&sd);
    if (!copy_surface_fitted(src_dev, src, sd.Width, sd.Height, producer_.Get(), width_, height_, content,
                             hr)) return observe(hr);
    if (FAILED(hr = produced_->Issue(D3DISSUE_END))) return broken_ = rebuild_ = true, hr; producer_pending_ = true;
    if ((hr = observe(finish_fence(produced_.Get(), producer_pending_))) != S_OK) return hr; if (!shared_) {
        if (FAILED(hr = src_dev->GetRenderTargetData(producer_.Get(), readback_.Get())))
            return observe(hr);
        D3DLOCKED_RECT in{}, out{};
        if (FAILED(hr = readback_->LockRect(&in, nullptr, D3DLOCK_READONLY)))
            return hr;
        if (SUCCEEDED(hr = upload_->LockRect(&out, nullptr, 0))) {
            for (unsigned row = 0; row < height_; ++row)
                memcpy(static_cast<char*>(out.pBits) + size_t(row) * out.Pitch,
                       static_cast<const char*>(in.pBits) + size_t(row) * in.Pitch, size_t(width_) * 4);
            hr = upload_->UnlockRect();
        }
        const HRESULT unl = readback_->UnlockRect();
        if (FAILED(hr) || FAILED(unl))
            return FAILED(hr) ? hr : unl;
        if (FAILED(hr = device_->UpdateSurface(upload_.Get(), nullptr, consumer_.Get(), nullptr)))
            return observe(hr);
    } Ptr<IDirect3DSurface9>
        tgt;
    WHEN(SUCCEEDED(hr = chain_->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &tgt)),
         hr = device_->StretchRect(consumer_.Get(), nullptr, tgt.Get(), nullptr, D3DTEXF_NONE));
    return FAILED(consumed_->Issue(D3DISSUE_END))
               ? (broken_ = rebuild_ = true, E_FAIL)
               : (consumer_pending_ = true, consumed_->GetData(nullptr, 0, D3DGETDATA_FLUSH), observe(hr)))
} // namespace detail

namespace {
struct Destination {
    Role role = Role::Main;
    HWND window = nullptr;
    bool borrowed = false, first_present = true, cadence = false;
    LONG_PTR style = 0, extended = 0;
    RECT original{};
    IDirect3DSwapChain9* chain = nullptr;
    unsigned width = 0, height = 0, failures = 0;
    std::unique_ptr<detail::ExclusiveOutput> exclusive;
};
struct {
    bool installed = false, source_available = false, prepared = false, blocked = false, dirty = false;
    IDirect3DDevice9Ex* device = nullptr;
    Resolution resolution;
    detail::SourceWindows windows{};
    std::array<Destination, role_count> destinations;
    std::array<Destination*, role_count> pending{};
    unsigned pending_count = 0;
    uintptr_t(__fastcall* original_acquire)() = nullptr;
    int64_t(__fastcall* original_output_init)(int64_t, int) = nullptr;
    WNDPROC original_input_wndproc = nullptr;
    int64_t(__fastcall* original_release)() = nullptr;
    double last_wake = 0, last_scan = 0, last_rebuild = 0;
    HANDLE timer = nullptr;
    bool timer_unavailable = false, sources_reported = false;
    std::wstring inventory_signature;
} pstate;

FN(void report_failure(Destination& d, const char* step, HRESULT hr),
   WHEN(d.failures++ < 4, log("ERROR: routed %s destination %s failed: %08lx", role_name(d.role), step, unsigned(hr))))
FN(bool same_resolution(const Resolution& a, const Resolution& b),
   for (unsigned i = 0; i < role_count;
        ++i) if (a.routed[i] != b.routed[i] ||
                 (a.routed[i] &&
                  (!EqualRect(&a.placement[i].destination, &b.placement[i].destination) ||
                   a.placement[i].stretch != b.placement[i].stretch || a.placement[i].mode != b.placement[i].mode ||
                   a.placement[i].refresh != b.placement[i].refresh || a.monitor[i].device != b.monitor[i].device ||
                   a.monitor[i].target != b.monitor[i].target))) return false;
   return true)
FN(bool read_record_slot(unsigned slot, uint8_t*& rec, std::string& err), rec = nullptr;
   auto* vec = game ? *reinterpret_cast<uint8_t* const*>(at(target::get().routing.record_vector)) : nullptr;
   if (!game || !vec) return fail_msg(err, !game ? "game module is not loaded" : "record vector is not published");
   auto* b = *reinterpret_cast<uint8_t* const*>(vec), *e = *reinterpret_cast<uint8_t* const*>(vec + 8),
   *cap = *reinterpret_cast<uint8_t* const*>(vec + 16);
   const size_t bytes = (b && e >= b) ? size_t(e - b) : 1;
   return (!b || e < b)                        ? fail_msg(err, "record vector bounds are invalid")
          : (cap && cap < e)                   ? fail_msg(err, "record vector capacity is smaller than its size")
          : (bytes % L::record_stride != 0)    ? fail_msg(err, "record vector is not a whole number of records")
          : (slot >= bytes / L::record_stride) ? fail_msg(err, "record slot is not published yet")
                                               : (rec = b + size_t(slot) * L::record_stride, true))
FN(bool read_records_and_roles(uint8_t*& out_b, unsigned& out_n, const int*& out_tbl, std::string& err),
   out_b = nullptr;
   out_n = 0; out_tbl = nullptr; if (!game) return fail_msg(err, "game module is not loaded");
   out_tbl = *reinterpret_cast<const int* const*>(at(target::get().routing.role_table));
   if (!out_tbl) return fail_msg(err, "role table is not published");
   auto* vec = *reinterpret_cast<uint8_t* const*>(at(target::get().routing.record_vector));
   if (!vec) return fail_msg(err, "record vector is not published");
   auto* b = *reinterpret_cast<uint8_t* const*>(vec), *e = *reinterpret_cast<uint8_t* const*>(vec + 8);
   const unsigned n = *reinterpret_cast<const unsigned*>(at(target::get().routing.record_count));
   return n > L::maximum_records ? fail_msg(err, "record count is out of range")
          : (!b && n)            ? fail_msg(err, "record vector has no storage")
          : (e < b || size_t(e - b) != size_t(n) * L::record_stride)
              ? fail_msg(err, "record vector bounds do not match the slot count")
              : (out_b = b, out_n = n, true))
FN(
    bool read_source_windows(detail::SourceWindows& wins, std::string& err), uint8_t* b = nullptr; unsigned n = 0;
    const int* tbl = nullptr;
    if (!detail::validate_role_table(err) || !read_records_and_roles(b, n, tbl, err)) return false;
    for (unsigned i = 0; i < role_count; ++i) {
        HWND w = *reinterpret_cast<HWND*>(b + size_t(tbl[i]) * L::record_stride + L::record_window);
        DWORD pid = 0;
        wins[i] = (w && GetWindowThreadProcessId(w, &pid) && pid == GetCurrentProcessId()) ? w : wins[i];
    } return true)
FN(void bounded_wait(FrameResult& res), if (gd::config.refresh <= 60) return;
   const double per = 1.0 / double(gd::config.refresh), now = seconds();
   if (!pstate.last_wake || now - pstate.last_wake > 4 * per ||
       per - (now - pstate.last_wake) <= 0) return (void)(pstate.last_wake = now);
   const double rem = std::min(per, per - (now - pstate.last_wake));
   WHEN(!pstate.timer && !pstate.timer_unavailable,
        (pstate.timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                               TIMER_ALL_ACCESS),
         pstate.timer_unavailable = !pstate.timer));
   LARGE_INTEGER due{.QuadPart = std::min(-1LL, -LONGLONG(rem * 10000000.0))};
   pstate.timer ? (void)(SetWaitableTimer(pstate.timer, &due, 0, nullptr, nullptr, FALSE) &&
                         WaitForSingleObject(pstate.timer, DWORD(rem * 1000.0) + 2))
                : Sleep(DWORD(rem * 1000.0));
   pstate.last_wake = seconds(); res.waited = true)
FN(void release_window(Destination& d), if (!d.window) return; const auto& r = d.original;
   d.borrowed
       ? WHEN(detach_native_window(d.window),
              (SetWindowLongPtrW(d.window, GWL_STYLE, d.style), SetWindowLongPtrW(d.window, GWL_EXSTYLE, d.extended),
               SetWindowPos(d.window, d.extended& WS_EX_TOPMOST ? HWND_TOPMOST : HWND_NOTOPMOST, r.left, r.top,
                            r.right - r.left, r.bottom - r.top,
                            SWP_FRAMECHANGED | SWP_NOACTIVATE |
                                (d.style & WS_VISIBLE ? SWP_SHOWWINDOW : SWP_HIDEWINDOW))))
       : (cancel_window(d.window), detach_window(d.window), (void)DestroyWindow(d.window));
   d.window = nullptr; d.borrowed = false)
FN(
    bool setup_window(Destination& d, HWND src, const Placement& pl, bool focusable), const auto& r = pl.destination;
    d.width = unsigned(r.right - r.left); d.height = unsigned(r.bottom - r.top);
    WindowTarget tgt{d.role, d.role == Role::Touch,
                     content_rect(d.width, d.height, native_touch_width, native_touch_height, pl.stretch)};
    if (src && !(GetWindowLongPtrW(src, GWL_STYLE) & WS_CHILD) && GetWindowRect(src, &d.original) &&
        attach_native_window(src, tgt)) {
        d.borrowed = true, d.window = src, d.style = GetWindowLongPtrW(src, GWL_STYLE),
        d.extended = GetWindowLongPtrW(src, GWL_EXSTYLE);
        const auto ex = d.extended & ~(WS_EX_WINDOWEDGE | WS_EX_CLIENTEDGE | WS_EX_STATICEDGE | WS_EX_DLGMODALFRAME |
                                       WS_EX_NOACTIVATE | WS_EX_TRANSPARENT);
        SetWindowLongPtrW(src, GWL_STYLE, (d.style & ~(WS_OVERLAPPEDWINDOW | WS_MINIMIZE | WS_MAXIMIZE)) | WS_POPUP);
        SetWindowLongPtrW(src, GWL_EXSTYLE, focusable ? ex : ex | WS_EX_NOACTIVATE);
        RECT cl{};
        POINT orig{};
        if (SetWindowPos(src, HWND_TOP, r.left, r.top, d.width, d.height,
                         SWP_FRAMECHANGED | SWP_SHOWWINDOW | SWP_NOACTIVATE) &&
            GetClientRect(src, &cl) && ClientToScreen(src, &orig) && orig.x == r.left && orig.y == r.top &&
            cl.right == LONG(d.width) && cl.bottom == LONG(d.height) && IsWindowVisible(src))
            return true;
        release_window(d);
    } WHEN(src, log("Routed %s: native HWND %p unavailable, trying dedicated window", role_name(d.role), src));
    if (!register_output_windows()) return false; wchar_t title[64];
    swprintf_s(title, L"GD %hs output", role_name(d.role));
    d.window = CreateWindowExW(focusable ? WS_EX_TOOLWINDOW : (WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW), window_class,
                               title, WS_POPUP | WS_VISIBLE, r.left, r.top, r.right - r.left, r.bottom - r.top, nullptr,
                               nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!d.window) return false; RECT cl{}; GetClientRect(d.window, &cl);
    WHEN(cl.right - cl.left != r.right - r.left || cl.bottom - cl.top != r.bottom - r.top,
         SetWindowPos(d.window, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOACTIVATE));
    attach_window(d.window, tgt); return true)
FN(bool create_destination_chain(IDirect3DDevice9Ex* dev, Destination& d, bool cadence, std::string& err),
   D3DPRESENT_PARAMETERS pp{.BackBufferWidth = d.width,
                            .BackBufferHeight = d.height,
                            .BackBufferFormat = D3DFMT_X8R8G8B8,
                            .BackBufferCount = 1,
                            .SwapEffect = D3DSWAPEFFECT_DISCARD,
                            .hDeviceWindow = d.window,
                            .Windowed = TRUE,
                            .PresentationInterval = cadence ? D3DPRESENT_INTERVAL_ONE : D3DPRESENT_INTERVAL_IMMEDIATE};
   const HRESULT hr = dev->CreateAdditionalSwapChain(&pp, &d.chain); char buf[256];
   return (FAILED(hr) || !d.chain)
              ? (sprintf_s(buf, "%s destination swapchain failed: %08lx (windowed presentation is required)",
                           role_name(d.role), unsigned(hr)),
                 err = buf, d.chain = nullptr, false)
              : (d.cadence = cadence, true))
FN(
    void prepare_game_outputs(const std::array<IDirect3DSurface9*, role_count>& srcs), std::string err;
    if (!detail::validate_role_table(err)) return WHEN(
        !pstate.blocked, log("Routed outputs waiting for four unique native role slots: %s", err.c_str())),
    (void)(pstate.blocked = true);
    pstate.blocked = false; IDirect3DDevice9Ex* dev = nullptr; for (auto* s : srcs) {
        IDirect3DDevice9* base = nullptr;
        WHEN(!dev && s && SUCCEEDED(s->GetDevice(&base)) && base,
             (base->QueryInterface(__uuidof(IDirect3DDevice9Ex), reinterpret_cast<void**>(&dev)), base->Release()));
    } if (!dev) return log("ERROR: routed sources expose no native D3D9Ex device; outputs stay off");
    auto ms = enumerate_monitors(); pstate.inventory_signature = inventory_signature(ms); pstate.last_scan = seconds();
    Resolution res; resolve(config(), ms, res); for (const auto& ln : res.log) log("Output inventory: %s", ln.c_str());
    WHEN(!detail::prepare(dev, res, err), log("ERROR: routed presentation not prepared: %s", err.c_str()));
    dev->Release())
HK(input_wndproc_hook, (HWND w, UINT m, WPARAM wp, LPARAM lp)->LRESULT,
   return !native_input_allowed(w, m)
              ? (WHEN(m == WM_TOUCH, CloseTouchInputHandle(reinterpret_cast<HTOUCHINPUT>(lp))), 0)
              : (pstate.original_input_wndproc ? pstate.original_input_wndproc(w, m, wp, lp) : 0));
HK(acquire_hook, ()->uintptr_t, WHEN(requested(), detail::release());
   const uintptr_t r = pstate.original_acquire ? pstate.original_acquire() : 0; pstate.blocked = false; return r);
HK(
    output_init_hook, (int64_t params, int slot)->int64_t,
    const int64_t r = pstate.original_output_init ? pstate.original_output_init(params, slot) : -1;
    if (r >= 0) try { detail::apply_source_contract(params, slot); } catch (...) {
        log("ERROR: routed source contract enforcement failed");
    } return r);
HK(
    release_hook, ()->int64_t,
    try { on_before_release(); } catch (...) {
        log("ERROR: routed release handling failed");
    } return pstate.original_release
        ? pstate.original_release()
        : 0);
} // namespace

namespace detail {
FN(bool expected_source_size(Role r, unsigned& w, unsigned& h),
   static constexpr unsigned sz[]{L::main_logical_width, L::main_logical_height, L::side_width, L::side_height,
                                  L::side_width, L::side_height, L::touch_width, L::touch_height};
   return unsigned(r) < role_count && (w = sz[unsigned(r) * 2], h = sz[unsigned(r) * 2 + 1], true))
FN(void apply_source_contract(int64_t params, int slot), if (!requested() || !game || !params) return;
   auto* tbl = *reinterpret_cast<const int* const*>(at(target::get().routing.role_table)); int role = -1;
   for (unsigned i = 0; tbl && i < role_count; ++i) role = tbl[i] == slot ? int(i) : role; unsigned w = 0, h = 0;
   if (role < 0 || !expected_source_size(Role(unsigned(role)), w, h)) return;
   auto* pp = reinterpret_cast<D3DPRESENT_PARAMETERS*>(params);
   WHEN(pp->BackBufferWidth != w || pp->BackBufferHeight != h,
        (log("Routed source %s slot %d: %ux%u follows the window client; restoring logical %ux%u",
             role_name(Role(unsigned(role))), slot, pp->BackBufferWidth, pp->BackBufferHeight, w, h),
         pp->BackBufferWidth = w, pp->BackBufferHeight = h));
   uint8_t* rec = nullptr; std::string err;
   if (!read_record_slot(unsigned(slot), rec,
                         err)) return log("WARNING: routed source %s slot %d is not in the published record vector: %s",
                                          role_name(Role(unsigned(role))), slot, err.c_str());
   auto* rw = reinterpret_cast<unsigned*>(rec + L::record_width),
   *rh = reinterpret_cast<unsigned*>(rec + L::record_height);
   WHEN(*rw != w || *rh != h,
        (log("Routed source %s slot %d: record %ux%u -> %ux%u", role_name(Role(unsigned(role))), slot, *rw, *rh, w, h),
         *rw = w, *rh = h));
   const HWND win = *reinterpret_cast<HWND*>(rec + L::record_window);
   WHEN(!config().routes[role].enabled && win, ShowWindow(win, SW_HIDE)))
FN(
    bool read_game_sources(std::array<IDirect3DSurface9*, role_count>& srcs, std::string& err), srcs.fill(nullptr);
    uint8_t* b = nullptr; unsigned n = 0; const int* tbl = nullptr;
    if (!read_records_and_roles(b, n, tbl, err)) return false;
    bool any = false; for (unsigned i = 0; i < role_count; ++i) {
        const int slot = tbl[i];
        if (slot == L::slot_absent)
            continue;
        if (slot < 0 || unsigned(slot) >= n) {
            err = "role slot is out of range";
            continue;
        }
        auto* wr = *reinterpret_cast<uint8_t* const*>(b + size_t(slot) * L::record_stride + L::record_target);
        auto* surf = wr ? *reinterpret_cast<IDirect3DSurface9**>(wr + L::render_target_surface) : nullptr;
        WHEN(surf, (srcs[i] = surf, any = true));
    } return any || fail_msg(err, "no role exposes a native source surface"))
FN(
    bool validate_role_table(std::string& err), err.clear(); uint8_t* b = nullptr; unsigned n = 0, pres = 0;
    const int* tbl = nullptr; if (!read_records_and_roles(b, n, tbl, err)) return false;
    if (n != role_count) return fail_msg(err, "the game must expose exactly four native output records");
    for (unsigned i = 0; i < role_count; ++i) {
        if (tbl[i] == L::slot_absent)
            continue;
        if (tbl[i] < 0 || unsigned(tbl[i]) >= n)
            return fail_msg(err, "role slot is out of range");
        ++pres;
        for (unsigned j = 0; j < i; ++j)
            if (tbl[j] == tbl[i])
                return fail_msg(err, "role slots are not unique");
    } return pres == role_count ||
    fail_msg(err, "a native output role is absent from the role table"))
FN(
    bool prepare(IDirect3DDevice9Ex* dev, const Resolution& res, std::string& err, const SourceWindows& wins),
    err.clear();
    if (!dev) return fail_msg(err, "no native device"); SourceWindows srcs = wins;
    if (game && (!read_source_windows(srcs, err) || (set_game_window(srcs[size_t(Role::Main)]), false))) return false;
    if (pstate.prepared && pstate.device == dev && pstate.windows == srcs &&
        same_resolution(pstate.resolution, res)) return true;
    const ScopedDpiAwareness dpi; dev->AddRef(); release(); pstate.device = dev; pstate.resolution = res;
    pstate.windows = srcs; pstate.prepared = true; ensure_input_bridge(); Resolution viable = res;
    for (unsigned i = 0; i < role_count; ++i) {
        auto& d = pstate.destinations[i] = Destination{Role(i)};
        WHEN(res.routed[i] && !setup_window(d, srcs[i] && !owns_window(srcs[i]) ? srcs[i] : nullptr, res.placement[i],
                                            d.role == cadence_role(res)),
             (viable.routed[i] = false,
              log("ERROR: routed %s destination window failed: %lu", role_name(d.role), GetLastError())));
    } HWND focus = nullptr;
    while (viable.routed_count()) {
        const Role role = cadence_role(viable);
        const auto idx = size_t(role);
        auto& d = pstate.destinations[idx];
        const bool cad = !focus;
        auto pl = res.placement[idx];
        bool desk_retry = false;
        viable.routed[idx] = false;
        for (;;) {
            const auto st = GetWindowLongPtrW(d.window, GWL_EXSTYLE);
            SetWindowLongPtrW(d.window, GWL_EXSTYLE, cad ? st & ~LONG_PTR(WS_EX_NOACTIVATE) : st | WS_EX_NOACTIVATE);
            if (pl.mode == OutputMode::Exclusive) {
                d.exclusive = std::make_unique<ExclusiveOutput>();
                d.exclusive->create(dev, d.window, focus ? focus : d.window, res.monitor[idx], d.width, d.height,
                                    pl.refresh, cad, err)
                    ? (void)(d.chain = d.exclusive->chain(), d.chain->AddRef(), d.cadence = cad)
                    : d.exclusive.reset();
            } else
                create_destination_chain(dev, d, cad, err);
            if (d.chain) {
                WHEN(cad, focus = d.window);
                log("Routed %s: window %p %ux%u at %ld,%ld cadence=%d owner=%s", role_name(role), d.window, d.width,
                    d.height, pl.destination.left, pl.destination.top, int(cad), d.borrowed ? "game" : "plugin");
                break;
            }
            log("ERROR: routed %s (%s HWND): %s", role_name(role), d.borrowed ? "game" : "plugin", err.c_str());
            const bool retry = d.borrowed;
            release_window(d);
            if (retry && setup_window(d, nullptr, pl, cad)) {
                log("Retrying %s on a dedicated window with the same presentation mode", role_name(role));
                continue;
            }
            const RECT desk = res.monitor[idx].desktop;
            if (role != Role::Main || pl.mode != OutputMode::Exclusive || desk_retry || IsRectEmpty(&desk) ||
                (!pl.refresh && EqualRect(&desk, &pl.destination)))
                break;
            desk_retry = true, pl.destination = desk, pl.refresh = 0;
            log("Retrying main in exclusive fullscreen at the selected monitor's desktop mode");
            if (!setup_window(d, srcs[idx], pl, cad))
                break;
        }
    } for (HWND src : srcs) WHEN(src && !owns_window(src), ShowWindow(src, SW_HIDE));
    if (!focus && res.routed_count()) {
        log("ERROR: no requested display could present. Check the output errors above.");
        if (routed_mode() &&
            MessageBoxW(nullptr,
                        L"None of the selected displays could start. Check gd-arena-fix.log beside the DLL.\n"
                        L"Retry display initialization? Cancel leaves routing suspended until a display change.",
                        L"GD Arena Fix", MB_RETRYCANCEL | MB_ICONERROR | MB_SETFOREGROUND) == IDRETRY)
            return release(), fail_msg(err, "display initialization retry requested");
    } WHEN(routed_mode() && focus && IsWindowVisible(focus), SetForegroundWindow(focus));
    pstate.inventory_signature = inventory_signature(enumerate_monitors());
    pstate.last_rebuild = pstate.last_scan = seconds(); return true)
FN(void release(), const ScopedDpiAwareness dpi; for (auto& d : pstate.destinations)
       WHEN(d.window,
            (cancel_window(d.window), WHEN(d.chain, (d.chain->Release(), d.chain = nullptr)), d.exclusive.reset()));
   for (auto& d : pstate.destinations) release_window(d);
   WHEN(pstate.device, (pstate.device->Release(), pstate.device = nullptr)); pstate.prepared = false;
   pstate.pending_count = 0; pstate.resolution = Resolution{}; pstate.windows = {})
FN(bool prepared(), return pstate.prepared)
FN(Role cadence_role(const Resolution& r),
   for (Role role : {Role::Main, Role::Touch, Role::Left, Role::Right}) if (r.routed[size_t(role)]) return role;
   return Role::Main)
FN(
    FrameResult copy(const std::array<IDirect3DSurface9*, role_count>& srcs, const Resolution& res), FrameResult out;
    pstate.pending_count = 0; if (!pstate.prepared || !pstate.device) return out; pump_window_messages();
    for (unsigned idx = 0; idx < role_count; ++idx) {
        auto& d = pstate.destinations[idx];
        auto* src = srcs[idx];
        if (!d.chain || !res.routed[idx] || !src)
            continue;
        D3DSURFACE_DESC desc{};
        HRESULT hr = src->GetDesc(&desc);
        if (FAILED(hr)) {
            report_failure(d, "source GetDesc", hr), out.failed++;
            continue;
        }
        const RECT c = content_rect(d.width, d.height, desc.Width, desc.Height, res.placement[idx].stretch);
        if (d.exclusive) {
            if ((hr = d.exclusive->copy(pstate.device, src, c)) != S_OK) {
                WHEN(FAILED(hr) && hr != E_PENDING, (report_failure(d, "exclusive copy", hr), ++out.failed));
                continue;
            }
        } else {
            IDirect3DSurface9* tgt = nullptr;
            if (FAILED(hr = d.chain->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &tgt)) || !tgt) {
                report_failure(d, "GetBackBuffer", hr), out.failed++;
                continue;
            }
            copy_surface_fitted(pstate.device, src, desc.Width, desc.Height, tgt, d.width, d.height, c, hr),
                tgt->Release();
            if (FAILED(hr)) {
                report_failure(d, "copy", hr), out.failed++;
                continue;
            }
        }
        pstate.pending[pstate.pending_count++] = &d, out.copied++;
    } return out)
FN(
    FrameResult present_copies(), FrameResult out;
    for (unsigned pass = 0; pass < 2; ++pass) for (unsigned i = 0; i < pstate.pending_count; ++i) {
        auto* d = pstate.pending[i];
        if ((pass == 0) == d->cadence)
            continue;
        const HRESULT hr =
            d->exclusive ? d->exclusive->present() : d->chain->Present(nullptr, nullptr, nullptr, nullptr, 0);
        if (FAILED(hr))
            report_failure(*d, "Present", hr), ++out.failed;
        else if (hr != S_PRESENT_OCCLUDED && hr != S_PRESENT_MODE_CHANGED) {
            WHEN(d->first_present,
                 (log("First routed %s present: HWND=%p mode=%s owner=%s", role_name(d->role), d->window,
                      d->exclusive ? "exclusive" : "borderless", d->borrowed ? "game" : "plugin"),
                  d->first_present = false));
            ++out.presented, out.cadence |= d->cadence;
        }
    } WHEN(!out.cadence, bounded_wait(out));
    return out)
FN(FrameResult present(const std::array<IDirect3DSurface9*, role_count>& srcs, const Resolution& res),
   FrameResult r = copy(srcs, res), p = present_copies();
   r.presented = p.presented; r.cadence = p.cadence; r.waited = p.waited; r.failed += p.failed; return r)
FN(HWND destination_window(Role r), return pstate.destinations[size_t(r)].window)
FN(IDirect3DSwapChain9* destination_chain(Role r), return pstate.destinations[size_t(r)].chain)
} // namespace detail

FN(bool routed_mode(), return requested() && pstate.installed)
FN(bool active(), return routed_mode() && pstate.prepared && !pstate.blocked)
FN(bool suppress_legacy_compose(), return routed_mode())
FN(bool suppress_side_patches(), return requested())
FN(void notify_display_change(), pstate.dirty = true)

FN(
    FrameResult present_frame(), FrameResult res; if (!routed_mode()) return res;
    auto idle = [&] { return pump_window_messages(), bounded_wait(res), res; };
    if (!pstate.source_available) return idle(); const double now = seconds(); bool rebuild = false;
    for (const auto& d : pstate.destinations) rebuild |= d.exclusive && d.exclusive->needs_rebuild();
    if (rebuild && pstate.device && now - pstate.last_rebuild >= 1.0) {
        DWORD fg_pid = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &fg_pid);
        if (fg_pid == GetCurrentProcessId()) {
            auto* dev = pstate.device;
            dev->AddRef(), detail::release();
            Resolution r;
            resolve(config(), enumerate_monitors(), r);
            std::string err;
            WHEN(!detail::prepare(dev, r, err), log("ERROR: exclusive output recovery failed: %s", err.c_str()));
            dev->Release();
        }
    } const bool scan = pstate.prepared && pstate.device && (!pstate.last_scan || now - pstate.last_scan >= 2.0);
    WHEN(scan, pstate.last_scan = now); if ((pstate.dirty || scan) && pstate.prepared && pstate.device) {
        pstate.dirty = false;
        auto ms = enumerate_monitors();
        if (const auto sig = inventory_signature(ms); sig != pstate.inventory_signature) {
            pstate.inventory_signature = sig;
            Resolution r;
            resolve(config(), ms, r);
            if (!same_resolution(pstate.resolution, r)) {
                for (const auto& ln : r.log)
                    log("Output re-resolve: %s", ln.c_str());
                std::string err;
                WHEN(!detail::prepare(pstate.device, r, err),
                     log("ERROR: routed presentation not re-prepared: %s", err.c_str()));
            }
        }
    } if (pstate.blocked && now - pstate.last_rebuild < 1.0) return ensure_input_bridge(),
                                        idle();
    std::array<IDirect3DSurface9*, role_count> srcs{}; std::string err;
    if (!detail::read_game_sources(srcs, err)) return WHEN(!pstate.sources_reported,
                                                           (pstate.sources_reported = true,
                                                            log("ERROR: routed sources unavailable: %s", err.c_str()))),
    idle();
    if (!detail::prepared()) {
        try {
            prepare_game_outputs(srcs);
        } catch (...) {
            detail::release(), log("ERROR: could not initialize routed destinations from the published frame");
        }
        if (!detail::prepared())
            return pstate.blocked = true, pstate.last_rebuild = now, idle();
    } pstate.sources_reported = false;
    Microsoft::WRL::ComPtr<IDirect3DSurface9> comp;
    if (const auto& dest = pstate.destinations[size_t(Role::Main)]; dest.chain) {
        auto& main = srcs[size_t(Role::Main)];
        comp.Attach(present_routed_overlay(pstate.device, main, dest.window, dest.width, dest.height,
                                           pstate.resolution.placement[size_t(Role::Main)].stretch));
        main = comp ? comp.Get() : main;
    } return detail::present(srcs, pstate.resolution))
FN(std::vector<HookRequest> hook_requests(), if (!requested() || !game) return {};
   const auto& p = target::get().routing;
   for (const auto* s : {&p.acquire, &p.output_init, &p.input_wndproc, &p.input_touch, &p.rebuild,
                         &p.release_presentation, &p.teardown})
       WHEN(memcmp(at(s->address), s->signature.storage.data(), s->signature.length) != 0,
            throw std::runtime_error("output routing signature mismatch; no routing hooks installed"));
   const auto* call = static_cast<const uint8_t*>(at(p.acquire_get_swapchain_return)) - 3;
   WHEN(call[0] != 0xff || call[1] != 0x50 || call[2] != 0x70,
        throw std::runtime_error("native acquisition GetSwapChain call site changed"));
   const auto* ld = static_cast<const uint8_t*>(at(p.acquire_get_swapchain_return)) - 21; int32_t off = 0;
   WHEN(ld[0] != 0x48 || ld[1] != 0x8b || ld[2] != 0x0d ||
            (memcpy(&off, ld + 3, 4),
             reinterpret_cast<uintptr_t>(ld + 7) + off != reinterpret_cast<uintptr_t>(at(p.device_object))),
        throw std::runtime_error("native acquisition does not read the game device object"));
   return {{at(p.acquire.address), reinterpret_cast<void*>(acquire_hook),
            reinterpret_cast<void**>(&pstate.original_acquire)},
           {at(p.output_init.address), reinterpret_cast<void*>(output_init_hook),
            reinterpret_cast<void**>(&pstate.original_output_init)},
           {at(p.input_wndproc.address), reinterpret_cast<void*>(input_wndproc_hook),
            reinterpret_cast<void**>(&pstate.original_input_wndproc)},
           {at(p.release_presentation.address), reinterpret_cast<void*>(release_hook),
            reinterpret_cast<void**>(&pstate.original_release)}})
FN(void on_hooks_enabled(), pstate.installed = true, ensure_input_bridge(),
   log("Output routing installed: presentation owns the native acquisition and output-init seams"))
FN(void on_device_ready(), pstate.source_available = true,
   pstate.blocked = pstate.sources_reported = pstate.dirty = false, pstate.last_wake = 0)
FN(void on_before_release(), detail::release(), set_game_window(nullptr))
FN(void on_before_reset(), pstate.source_available = false, on_before_release())
FN(bool reject_auxiliary_chain(uintptr_t ret, unsigned idx),
   return routed_mode() && idx != 0 && game &&
          ret == reinterpret_cast<uintptr_t>(at(target::get().routing.acquire_get_swapchain_return)))
FN(void shutdown(), detail::release(), pstate.installed = false,
   WHEN(pstate.timer, (CloseHandle(pstate.timer), pstate.timer = nullptr)))
} // namespace gd::routing
#undef HK
#undef FN
#undef WHEN
