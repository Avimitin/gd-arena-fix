#pragma once
#include "mod.h"
#include <array>
#include <string>
#include <vector>

namespace gd::routing {
enum class Role : unsigned { Main = 0, Left = 1, Right = 2, Touch = 3 };
inline constexpr size_t role_count = 4;
inline constexpr unsigned native_touch_width = 800, native_touch_height = 1280;

class ScopedDpiAwareness {
    void* previous_ = nullptr;

  public:
    ScopedDpiAwareness();
    ~ScopedDpiAwareness();
    ScopedDpiAwareness(const ScopedDpiAwareness&) = delete;
    ScopedDpiAwareness& operator=(const ScopedDpiAwareness&) = delete;
};
const char* role_name(Role role);
const wchar_t* role_section(Role role);
enum class SelectorKind { Invalid, Primary, Device, Target };
SelectorKind classify_selector(const std::wstring& text);
enum class OutputMode { Borderless, Exclusive };

struct RouteConfig {
    bool enabled = false;
    std::wstring monitor;
    int x = 0, y = 0;
    unsigned width = 0, height = 0;
    bool stretch = false, render_live2d = true;
    OutputMode mode = OutputMode::Borderless;
    unsigned refresh = 0;
};
struct Config {
    bool enabled = false, missing_monitor_primary = false;
    std::array<RouteConfig, role_count> routes{};
    bool custom_routing = true, force_result_live2d = false;
};
struct MonitorInfo {
    std::wstring device, target;
    RECT desktop{};
    bool primary = false;
};
enum class RouteIssue {
    None,
    SelectorInvalid,
    MonitorMissing,
    PrimaryFallback,
    CloneSharedDesktop,
    DestinationOverflow,
    ExclusiveConflict
};
struct Placement {
    RECT destination{}, content{};
    bool stretch = false;
    OutputMode mode = OutputMode::Borderless;
    unsigned refresh = 0;
};
struct Resolution {
    std::array<MonitorInfo, role_count> monitor{};
    std::array<bool, role_count> has_monitor{};
    std::array<Placement, role_count> placement{};
    std::array<bool, role_count> routed{};
    std::array<RouteIssue, role_count> issues{};
    std::vector<std::string> log;
    unsigned routed_count() const {
        return unsigned(routed[0]) + unsigned(routed[1]) + unsigned(routed[2]) + unsigned(routed[3]);
    }
};

bool parse_config(const wchar_t* ini_path, Config& out, std::string& error);
std::vector<MonitorInfo> enumerate_monitors();
std::wstring inventory_signature(const std::vector<MonitorInfo>& monitors);
void resolve(const Config&, const std::vector<MonitorInfo>&, Resolution& out);
bool place_route(const MonitorInfo&, const RouteConfig&, Placement& placement, RouteIssue& issue);
RECT content_rect(unsigned dest_width, unsigned dest_height, unsigned source_width, unsigned source_height,
                  bool stretch);
bool map_pointer(const RECT& content, unsigned native_width, unsigned native_height, POINT client, POINT& native);

bool load(const wchar_t* ini_path);
const Config& config();
bool requested();
const std::string& last_error();
bool characters_shown(Role role);
bool suppress_live2d_draw(Role role);
bool suppress_side_compositing(Role role);
bool routed_mode();
bool active();
void shutdown();

struct HookRequest {
    void* target;
    void* replacement;
    void** original;
};
std::vector<HookRequest> hook_requests();
void on_hooks_enabled();
void on_device_ready();
void on_before_reset();
void on_before_release();
bool reject_auxiliary_chain(uintptr_t return_address, unsigned index);

struct FrameResult {
    unsigned copied = 0, presented = 0, failed = 0;
    bool cadence = false, waited = false;
};
FrameResult present_frame();
bool suppress_legacy_compose();
bool suppress_side_patches();
void notify_display_change();

bool image_contains(const void* pointer);
void configure_window_option(uintptr_t literal, uintptr_t topology_return, uintptr_t style_return);
void clear_window_option();
bool window_option_configured();
bool authorize_window_option(const void* name, uintptr_t return_address);
} // namespace gd::routing
