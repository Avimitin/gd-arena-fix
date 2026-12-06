#include "routing.h"
#include <cstdarg>

namespace gd::routing {
namespace {
const MonitorInfo* primary_monitor(const std::vector<MonitorInfo>& monitors) {
    for (const auto& monitor : monitors)
        if (monitor.primary)
            return &monitor;
    return monitors.empty() ? nullptr : &monitors.front();
}
const MonitorInfo* match_monitor(const std::wstring& selector, const std::vector<MonitorInfo>& monitors) {
    switch (classify_selector(selector)) {
    case SelectorKind::Primary:
        return primary_monitor(monitors);
    case SelectorKind::Device:
        for (const auto& monitor : monitors)
            if (!_wcsicmp(monitor.device.c_str(), selector.c_str()))
                return &monitor;
        return nullptr;
    case SelectorKind::Target:
        for (const auto& monitor : monitors)
            if (!monitor.target.empty() && !_wcsicmp(monitor.target.c_str(), selector.c_str()))
                return &monitor;
        return nullptr;
    case SelectorKind::Invalid:
        return nullptr;
    }
    return nullptr;
}
bool same_desktop(const RECT& a, const RECT& b) {
    return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom;
}
void add_log(Resolution& out, const char* format, ...) {
    char text[512];
    va_list args;
    va_start(args, format);
    vsnprintf_s(text, sizeof(text), _TRUNCATE, format, args);
    va_end(args);
    out.log.emplace_back(text);
}
} // namespace

namespace {
using SetDpiContext = void*(WINAPI*)(void*);
SetDpiContext set_dpi_context() {
    static SetDpiContext function = [] {
        HMODULE user = GetModuleHandleW(L"user32.dll");
        return user ? reinterpret_cast<SetDpiContext>(GetProcAddress(user, "SetThreadDpiAwarenessContext")) : nullptr;
    }();
    return function;
}
void* const per_monitor_aware_v2 = reinterpret_cast<void*>(static_cast<intptr_t>(-4));
} // namespace

ScopedDpiAwareness::ScopedDpiAwareness() {
    if (auto function = set_dpi_context())
        previous_ = function(per_monitor_aware_v2);
}
ScopedDpiAwareness::~ScopedDpiAwareness() {
    if (previous_)
        if (auto function = set_dpi_context())
            function(previous_);
}

std::vector<MonitorInfo> enumerate_monitors() {
    const ScopedDpiAwareness dpi;
    std::vector<MonitorInfo> monitors;
    for (DWORD index = 0;; ++index) {
        DISPLAY_DEVICEW adapter{};
        adapter.cb = sizeof(adapter);
        if (!EnumDisplayDevicesW(nullptr, index, &adapter, 0))
            break;
        if (!(adapter.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP))
            continue;
        if (adapter.StateFlags & DISPLAY_DEVICE_MIRRORING_DRIVER)
            continue;
        DEVMODEW mode{};
        mode.dmSize = sizeof(mode);
        if (!EnumDisplaySettingsExW(adapter.DeviceName, ENUM_CURRENT_SETTINGS, &mode, 0))
            continue;
        MonitorInfo info;
        info.device = adapter.DeviceName;
        info.desktop = {mode.dmPosition.x, mode.dmPosition.y, mode.dmPosition.x + LONG(mode.dmPelsWidth),
                        mode.dmPosition.y + LONG(mode.dmPelsHeight)};
        info.primary = (adapter.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE) != 0;
        DISPLAY_DEVICEW target{};
        target.cb = sizeof(target);
        if (EnumDisplayDevicesW(adapter.DeviceName, 0, &target, EDD_GET_DEVICE_INTERFACE_NAME))
            info.target = target.DeviceID;
        monitors.push_back(std::move(info));
    }
    return monitors;
}

std::wstring inventory_signature(const std::vector<MonitorInfo>& monitors) {
    std::wstring signature;
    for (const auto& monitor : monitors)
        signature += monitor.device + L"|" + monitor.target + L"|" + std::to_wstring(monitor.desktop.left) + L"," +
                     std::to_wstring(monitor.desktop.top) + L"," + std::to_wstring(monitor.desktop.right) + L"," +
                     std::to_wstring(monitor.desktop.bottom) + L"|" + (monitor.primary ? L"1" : L"0") + L";";
    return signature;
}

bool place_route(const MonitorInfo& monitor, const RouteConfig& route, Placement& placement, RouteIssue& issue) {
    placement = Placement{};
    issue = RouteIssue::None;
    // Every coordinate is validated in 64 bits before it reaches a LONG.
    const int64_t monitor_width = int64_t(monitor.desktop.right) - monitor.desktop.left;
    const int64_t monitor_height = int64_t(monitor.desktop.bottom) - monitor.desktop.top;
    const int64_t width = route.width ? int64_t(route.width) : monitor_width;
    const int64_t height = route.height ? int64_t(route.height) : monitor_height;
    const int64_t left = int64_t(monitor.desktop.left) + route.x;
    const int64_t top = int64_t(monitor.desktop.top) + route.y;
    constexpr int64_t limit = 0x7fffffffLL;
    if (width <= 0 || height <= 0 || width > 16384 || height > 16384 || left < -limit || left > limit || top < -limit ||
        top > limit || left + width > limit || top + height > limit) {
        issue = RouteIssue::DestinationOverflow;
        return false;
    }
    placement.stretch = route.stretch;
    placement.mode = route.mode;
    placement.refresh = route.refresh;
    placement.destination = {LONG(left), LONG(top), LONG(left + width), LONG(top + height)};
    return true;
}

void resolve(const Config& config, const std::vector<MonitorInfo>& monitors, Resolution& out) {
    out = Resolution{};
    if (!config.enabled || !config.custom_routing)
        return;
    for (const auto& monitor : monitors)
        add_log(out, "Monitor %ls target=%ls desktop=%ld,%ld-%ld,%ld primary=%d", monitor.device.c_str(),
                monitor.target.empty() ? L"<none>" : monitor.target.c_str(), monitor.desktop.left, monitor.desktop.top,
                monitor.desktop.right, monitor.desktop.bottom, int(monitor.primary));
    for (unsigned index = 0; index < role_count; ++index) {
        const auto role = Role(index);
        const auto& route = config.routes[index];
        if (!route.enabled)
            continue;
        const MonitorInfo* monitor = match_monitor(route.monitor, monitors);
        if (!monitor) {
            if (classify_selector(route.monitor) == SelectorKind::Invalid) {
                out.issues[index] = RouteIssue::SelectorInvalid;
                add_log(out, "%s: selector is invalid; the route stays off", role_name(role));
                continue;
            }
            if (config.missing_monitor_primary) {
                monitor = primary_monitor(monitors);
                out.issues[index] = RouteIssue::PrimaryFallback;
                if (monitor)
                    add_log(out, "%s: monitor %ls is missing; using primary %ls", role_name(role),
                            route.monitor.c_str(), monitor->device.c_str());
            }
            if (!monitor) {
                out.issues[index] = RouteIssue::MonitorMissing;
                add_log(out, "%s: monitor %ls is missing; the route stays off", role_name(role), route.monitor.c_str());
                continue;
            }
        }
        Placement placement;
        RouteIssue issue = RouteIssue::None;
        if (!place_route(*monitor, route, placement, issue)) {
            out.issues[index] = issue;
            add_log(out, "%s: destination rectangle is not representable; the route stays off", role_name(role));
            continue;
        }
        out.monitor[index] = *monitor;
        out.has_monitor[index] = true;
        out.placement[index] = placement;
        out.routed[index] = true;
        add_log(out, "%s: %ls (%ld,%ld-%ld,%ld) -> destination %ld,%ld-%ld,%ld fit=%s", role_name(role),
                monitor->device.c_str(), monitor->desktop.left, monitor->desktop.top, monitor->desktop.right,
                monitor->desktop.bottom, placement.destination.left, placement.destination.top,
                placement.destination.right, placement.destination.bottom, route.stretch ? "stretch" : "contain");
    }
    // Cloned monitors (or one monitor used by several routes) share a single
    // desktop surface; independent images need an extended desktop.
    std::array<bool, role_count> conflicts{};
    for (unsigned first = 0; first < role_count; ++first) {
        if (!out.routed[first])
            continue;
        for (unsigned second = first + 1; second < role_count; ++second) {
            if (!out.routed[second] || !out.has_monitor[second])
                continue;
            const bool same_device =
                _wcsicmp(out.monitor[first].device.c_str(), out.monitor[second].device.c_str()) == 0;
            const bool same_surface = same_desktop(out.monitor[first].desktop, out.monitor[second].desktop);
            if ((same_device || same_surface) && (out.placement[first].mode == OutputMode::Exclusive ||
                                                  out.placement[second].mode == OutputMode::Exclusive)) {
                conflicts[first] = conflicts[second] = true;
                add_log(out, "%s and %s conflict: an exclusive output needs its own monitor; both routes stay off",
                        role_name(Role(first)), role_name(Role(second)));
            }
            if (same_device)
                continue;
            if (same_surface) {
                out.issues[second] = RouteIssue::CloneSharedDesktop;
                add_log(out, "%s and %s share desktop %ld,%ld-%ld,%ld; cloned monitors show one surface",
                        role_name(Role(first)), role_name(Role(second)), out.monitor[first].desktop.left,
                        out.monitor[first].desktop.top, out.monitor[first].desktop.right,
                        out.monitor[first].desktop.bottom);
            }
        }
    }
    for (unsigned index = 0; index < role_count; ++index) {
        if (conflicts[index]) {
            out.routed[index] = false;
            out.issues[index] = RouteIssue::ExclusiveConflict;
        }
    }
}

RECT content_rect(unsigned dest_width, unsigned dest_height, unsigned source_width, unsigned source_height,
                  bool stretch) {
    if (!dest_width || !dest_height)
        return RECT{0, 0, 0, 0};
    const RECT full{0, 0, LONG(dest_width), LONG(dest_height)};
    if (stretch || !source_width || !source_height)
        return full;
    unsigned width = 0, height = 0;
    if (uint64_t(dest_width) * source_height <= uint64_t(dest_height) * source_width) {
        width = dest_width;
        height = unsigned((uint64_t(source_height) * dest_width * 2 + source_width) / (uint64_t(source_width) * 2));
    } else {
        height = dest_height;
        width = unsigned((uint64_t(source_width) * dest_height * 2 + source_height) / (uint64_t(source_height) * 2));
    }
    if (!width)
        width = 1;
    if (!height)
        height = 1;
    if (width > dest_width)
        width = dest_width;
    if (height > dest_height)
        height = dest_height;
    const LONG left = (LONG(dest_width) - LONG(width)) / 2;
    const LONG top = (LONG(dest_height) - LONG(height)) / 2;
    return RECT{left, top, left + LONG(width), top + LONG(height)};
}

bool map_pointer(const RECT& content, unsigned native_width, unsigned native_height, POINT client, POINT& native) {
    if (!native_width || !native_height)
        return false;
    if (client.x < content.left || client.x >= content.right || client.y < content.top || client.y >= content.bottom)
        return false;
    const int64_t width = int64_t(content.right) - content.left;
    const int64_t height = int64_t(content.bottom) - content.top;
    if (width <= 0 || height <= 0)
        return false;
    int64_t x = (int64_t(client.x - content.left) * native_width) / width;
    int64_t y = (int64_t(client.y - content.top) * native_height) / height;
    if (x < 0)
        x = 0;
    if (y < 0)
        y = 0;
    if (x > int64_t(native_width) - 1)
        x = int64_t(native_width) - 1;
    if (y > int64_t(native_height) - 1)
        y = int64_t(native_height) - 1;
    native = {LONG(x), LONG(y)};
    return true;
}
} // namespace gd::routing
