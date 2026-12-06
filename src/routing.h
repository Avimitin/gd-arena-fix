#pragma once
#include "mod.h"
#include <array>
#include <string>
#include <vector>

// Physical output routing: four independent logical outputs (main, left,
// right, touch) presented through borderless or exclusive fullscreen outputs.
// Configuration is restart-applied; the game keeps all four native logical
// sources regardless of how many of them are routed.
namespace gd::routing {
enum class Role : unsigned { Main = 0, Left = 1, Right = 2, Touch = 3 };
inline constexpr size_t role_count = 4;
// Native touch/mouse logical extent (the game normalises client fractions by
// the verified profile constants touch_scale_x/touch_scale_y).
inline constexpr unsigned native_touch_width = 800, native_touch_height = 1280;

// Scoped per-monitor-v2 DPI awareness for owned window geometry. Only the
// calling thread is affected and the previous context is restored on exit; the
// game's process-wide awareness is never changed. A system without
// SetThreadDpiAwarenessContext falls back to the process default.
class ScopedDpiAwareness {
  public:
    ScopedDpiAwareness();
    ~ScopedDpiAwareness();
    ScopedDpiAwareness(const ScopedDpiAwareness&) = delete;
    ScopedDpiAwareness& operator=(const ScopedDpiAwareness&) = delete;

  private:
    void* previous_ = nullptr;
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
    unsigned width = 0, height = 0; // 0,0 means the selected monitor extent
    bool stretch = false;
    // Routed only: per-side opt-out of the optional Live2D character pair.
    // Absent in the INI means true (today's full-content behaviour). Kept last so
    // existing positional initialisers keep their meaning.
    bool render_live2d = true;
    OutputMode mode = OutputMode::Borderless;
    unsigned refresh = 0; // exclusive scanout Hz; 0 follows the current desktop
};
struct Config {
    bool enabled = false;
    bool missing_monitor_primary = false;
    std::array<RouteConfig, role_count> routes{};
    bool custom_routing = true; // Existing enabled INIs use the cabinet router.
};
struct MonitorInfo {
    std::wstring device; // \\.\DISPLAYn
    std::wstring target; // display interface path, empty when unavailable
    RECT desktop{};      // physical desktop pixels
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
    RECT destination{}; // desktop window rectangle (physical pixels)
    RECT content{};     // source image area in client/backbuffer space
    bool stretch = false;
    OutputMode mode = OutputMode::Borderless;
    unsigned refresh = 0;
};
struct Resolution {
    // Owned monitor copies: re-enumeration must not leave dangling pointers.
    std::array<MonitorInfo, role_count> monitor{};
    std::array<bool, role_count> has_monitor{};
    std::array<Placement, role_count> placement{};
    std::array<bool, role_count> routed{};
    std::array<RouteIssue, role_count> issues{};
    std::vector<std::string> log;
    unsigned routed_count() const {
        unsigned count = 0;
        for (bool value : routed)
            count += value ? 1u : 0u;
        return count;
    }
};

// Strict INI/environment parsing. Returns false and sets `error` for any
// malformed, truncated, overflowing or ambiguous value; a false result must
// never be converted into a working-looking default.
bool parse_config(const wchar_t* ini_path, Config& out, std::string& error);
std::vector<MonitorInfo> enumerate_monitors();
// Identity of the current inventory (device, display interface path, desktop
// rectangle, primary flag). Used to decide whether a re-resolve is required.
std::wstring inventory_signature(const std::vector<MonitorInfo>& monitors);
// Maps enabled routes onto the inventory. Per-route problems are recorded in
// `out.issues`/`out.log`; the call itself always succeeds so one bad route
// cannot take the others down.
void resolve(const Config&, const std::vector<MonitorInfo>&, Resolution& out);
bool place_route(const MonitorInfo&, const RouteConfig&, Placement& placement, RouteIssue& issue);
RECT content_rect(unsigned dest_width, unsigned dest_height, unsigned source_width, unsigned source_height,
                  bool stretch);
// Pointer mapping shared by presentation and input: client point -> native
// logical point. Returns false when the point lies in a letterbox bar or
// outside the content.
bool map_pointer(const RECT& content, unsigned native_width, unsigned native_height, POINT client, POINT& native);

// ---- module state -------------------------------------------------------
bool load(const wchar_t* ini_path);
const Config& config();
bool requested(); // [outputs] Enabled=1 and the configuration parsed
const std::string& last_error();
// Routed render policy, derived only from configuration (never from a resolved
// monitor set, so a disconnected monitor cannot permanently suppress a side):
//  - a route that is configured off never shows its output, so the optional
//    compositing copies proven to belong to that side are skipped;
//  - the same rule drives the independent per-side Live2D draw gate: the side
//    screen's Live2D draw callback returns without drawing when that side
//    cannot show a character. The proven draw dataflow is
//    saved_characters[0] -> placements 1/3 -> render group 1 -> left screen and
//    saved_characters[1] -> placements 2/5 -> render group 2 -> right screen,
//    so a side is suppressed without touching the other side, the main screen,
//    the touch panel, model creation, shared Cubism updates or cleanup.
bool characters_shown(Role role);
bool suppress_live2d_draw(Role role);
bool suppress_side_compositing(Role role);
// True once the native seams are installed: the routed path owns presentation
// and pacing even when no route is enabled or no destination could be built.
bool routed_mode();
// True when at least one destination is currently presentable.
bool active();
void shutdown();

// Native seam hooks join the single installation transaction owned by
// install_timing_and_present(). hook_requests() validates every signature and
// throws before anything is mutated; on_hooks_enabled() runs only after the
// whole transaction (timing patches included) committed.
struct HookRequest {
    void* target;
    void* replacement;
    void** original;
};
std::vector<HookRequest> hook_requests();
void on_hooks_enabled();
void on_device_ready();
void on_before_reset();
// The game frees its presentation objects (rebuild and terminal cleanup):
// destinations and held contacts must be gone before the original runs.
void on_before_release();
// True when the auxiliary GetSwapChain answer must be denied so the game uses
// its own additional-chain fallback. Only the verified acquisition caller and
// only in routed mode.
bool reject_auxiliary_chain(uintptr_t return_address, unsigned index);

struct FrameResult {
    unsigned copied = 0, presented = 0, failed = 0;
    bool cadence = false;
    bool waited = false;
};
// Called from the present-all detour. Owns copy, present and the bounded wait
// used when no cadence route can present.
FrameResult present_frame();
bool suppress_legacy_compose();
bool suppress_side_patches();
// Display topology changed; re-resolved on the device thread at the next frame.
void notify_display_change();
} // namespace gd::routing
