#include "routing_present.h"
#include "routing_exclusive.h"
#include <cstdio>
#include <memory>

// Sources are native surfaces from the game's real or Spice-emulated chains.
// Borderless destinations use same-device additional swapchains. Exclusive
// destinations use independent native devices and synchronized image transfer.
namespace gd::routing {
namespace {
using Acquire = uintptr_t(__fastcall*)();
using OutputInit = int64_t(__fastcall*)(int64_t, int);

namespace routing_layout = target::layout::routing;

struct Destination {
    Role role = Role::Main;
    HWND window = nullptr;
    bool borrowed = false;
    LONG_PTR style = 0, extended = 0;
    RECT original{};
    bool first_present = true;
    IDirect3DSwapChain9* chain = nullptr;
    unsigned width = 0, height = 0;
    bool cadence = false;
    unsigned failures = 0;
    std::unique_ptr<detail::ExclusiveOutput> exclusive;
};
struct State {
    bool installed = false;
    bool source_available = false;
    bool prepared = false;
    bool blocked = false;
    bool dirty = false;
    IDirect3DDevice9Ex* device = nullptr;
    Resolution resolution;
    detail::SourceWindows windows{};
    std::array<Destination, role_count> destinations;
    std::array<Destination*, role_count> pending{};
    unsigned pending_count = 0;
    Acquire original_acquire = nullptr;
    OutputInit original_output_init = nullptr;
    WNDPROC original_input_wndproc = nullptr;
    using Release = int64_t(__fastcall*)();
    Release original_release = nullptr;
    LARGE_INTEGER frequency{};
    double last_wake = 0;
    HANDLE timer = nullptr;
    bool timer_unavailable = false;
    bool sources_reported = false;
    std::wstring inventory_signature;
    double last_scan = 0;
    double last_rebuild = 0;
};
State state;

const char* hresult_text(HRESULT result) {
    static thread_local char text[32];
    sprintf_s(text, "%08lx", unsigned(result));
    return text;
}
bool displayed(HRESULT result) {
    // S_PRESENT_OCCLUDED / S_PRESENT_MODE_CHANGED succeed without displaying a
    // frame, so they must not count as a cadence present.
    return SUCCEEDED(result) && result != S_PRESENT_OCCLUDED && result != S_PRESENT_MODE_CHANGED;
}
void report_failure(Destination& destination, const char* step, HRESULT result) {
    if (destination.failures++ < 4)
        log("ERROR: routed %s destination %s failed: %s", role_name(destination.role), step, hresult_text(result));
}
bool same_resolution(const Resolution& a, const Resolution& b) {
    for (unsigned index = 0; index < role_count; ++index) {
        if (a.routed[index] != b.routed[index])
            return false;
        if (!a.routed[index])
            continue;
        const auto& left = a.placement[index].destination;
        const auto& right = b.placement[index].destination;
        if (left.left != right.left || left.top != right.top || left.right != right.right ||
            left.bottom != right.bottom || a.placement[index].stretch != b.placement[index].stretch ||
            a.placement[index].mode != b.placement[index].mode ||
            a.placement[index].refresh != b.placement[index].refresh ||
            a.monitor[index].device != b.monitor[index].device || a.monitor[index].target != b.monitor[index].target)
            return false;
    }
    return true;
}
struct RecordVector {
    uint8_t* begin = nullptr;
    unsigned count = 0;
};
// Native output initialisation grows the record vector one slot at a time while
// the global slot count is already final, so the per-slot path validates the
// current vector contents and slot availability instead of the final count.
bool read_record_slot(unsigned slot, uint8_t*& record, std::string& error) {
    record = nullptr;
    if (!game) {
        error = "game module is not loaded";
        return false;
    }
    auto vector_object = *reinterpret_cast<uint8_t* const*>(at(target::get().routing.record_vector));
    if (!vector_object) {
        error = "record vector is not published";
        return false;
    }
    auto begin = *reinterpret_cast<uint8_t* const*>(vector_object + 0);
    auto end = *reinterpret_cast<uint8_t* const*>(vector_object + 8);
    auto capacity = *reinterpret_cast<uint8_t* const*>(vector_object + 16);
    if (!begin || end < begin) {
        error = "record vector bounds are invalid";
        return false;
    }
    if (capacity && capacity < end) {
        error = "record vector capacity is smaller than its size";
        return false;
    }
    const size_t bytes = size_t(end - begin);
    if (bytes % routing_layout::record_stride != 0) {
        error = "record vector is not a whole number of records";
        return false;
    }
    if (slot >= bytes / routing_layout::record_stride) {
        error = "record slot is not published yet";
        return false;
    }
    record = begin + size_t(slot) * routing_layout::record_stride;
    return true;
}
bool read_record_vector(RecordVector& out, std::string& error) {
    out = RecordVector{};
    if (!game) {
        error = "game module is not loaded";
        return false;
    }
    const auto& profile = target::get();
    auto vector_object = *reinterpret_cast<uint8_t* const*>(at(profile.routing.record_vector));
    if (!vector_object) {
        error = "record vector is not published";
        return false;
    }
    auto begin = *reinterpret_cast<uint8_t* const*>(vector_object + 0);
    auto end = *reinterpret_cast<uint8_t* const*>(vector_object + 8);
    const unsigned count = *reinterpret_cast<const unsigned*>(at(profile.routing.record_count));
    if (count > routing_layout::maximum_records) {
        error = "record count is out of range";
        return false;
    }
    if (!begin && count) {
        error = "record vector has no storage";
        return false;
    }
    if (end < begin || size_t(end - begin) != size_t(count) * routing_layout::record_stride) {
        error = "record vector bounds do not match the slot count";
        return false;
    }
    out.begin = begin;
    out.count = count;
    return true;
}
// Records are in device slot order, which need not match logical role order.
bool read_source_windows(detail::SourceWindows& windows, std::string& error) {
    RecordVector vector;
    if (!detail::validate_role_table(error) || !read_record_vector(vector, error))
        return false;
    auto table = *reinterpret_cast<const int* const*>(at(target::get().routing.role_table));
    for (unsigned index = 0; index < role_count; ++index) {
        auto record = vector.begin + size_t(table[index]) * routing_layout::record_stride;
        HWND window = *reinterpret_cast<HWND*>(record + routing_layout::record_window);
        DWORD process = 0;
        if (window && GetWindowThreadProcessId(window, &process) && process == GetCurrentProcessId())
            windows[index] = window;
    }
    return true;
}
double now_seconds() {
    if (!state.frequency.QuadPart)
        QueryPerformanceFrequency(&state.frequency);
    LARGE_INTEGER counter;
    QueryPerformanceCounter(&counter);
    return double(counter.QuadPart) / double(state.frequency.QuadPart);
}
// Bounded wait used when no cadence present displayed a frame. The engine's own
// frame sleep is patched out above 60 Hz, so routing must supply the pacing
// instead of busy-spinning.
void bounded_wait(FrameResult& result) {
    if (gd::config.refresh <= 60)
        return; // the native wait still paces the loop at 60 Hz.
    const double period = 1.0 / double(gd::config.refresh);
    const double now = now_seconds();
    if (!state.last_wake || now - state.last_wake > 4 * period) {
        state.last_wake = now;
        return;
    }
    double remaining = period - (now - state.last_wake);
    if (remaining <= 0) {
        state.last_wake = now;
        return;
    }
    if (remaining > period)
        remaining = period;
    if (!state.timer && !state.timer_unavailable) {
        state.timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        state.timer_unavailable = state.timer == nullptr;
    }
    if (state.timer) {
        LARGE_INTEGER due;
        due.QuadPart = -LONGLONG(remaining * 10000000.0);
        if (due.QuadPart == 0)
            due.QuadPart = -1;
        if (SetWaitableTimer(state.timer, &due, 0, nullptr, nullptr, FALSE))
            WaitForSingleObject(state.timer, DWORD(remaining * 1000.0) + 2);
    } else {
        Sleep(DWORD(remaining * 1000.0));
    }
    state.last_wake = now_seconds();
    result.waited = true;
}
HWND create_destination_window(Role role, bool focusable, const RECT& rectangle) {
    if (!register_output_windows())
        return nullptr;
    wchar_t title[64];
    swprintf_s(title, L"GD %hs output", role_name(role));
    const DWORD extended = focusable ? WS_EX_TOOLWINDOW : (WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW);
    HWND window = CreateWindowExW(extended, L"GdArenaFixOutput", title, WS_POPUP | WS_VISIBLE, rectangle.left,
                                  rectangle.top, rectangle.right - rectangle.left, rectangle.bottom - rectangle.top,
                                  nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!window)
        return nullptr;
    RECT client{};
    GetClientRect(window, &client);
    if (client.right - client.left != rectangle.right - rectangle.left ||
        client.bottom - client.top != rectangle.bottom - rectangle.top)
        SetWindowPos(window, HWND_TOP, rectangle.left, rectangle.top, rectangle.right - rectangle.left,
                     rectangle.bottom - rectangle.top, SWP_NOACTIVATE);
    return window;
}
void release_window(Destination& d) {
    if (!d.window)
        return;
    if (d.borrowed) {
        if (detach_native_window(d.window)) {
            SetWindowLongPtrW(d.window, GWL_STYLE, d.style);
            SetWindowLongPtrW(d.window, GWL_EXSTYLE, d.extended);
            const auto& r = d.original;
            // Exclusive D3D can promote the focus window to the topmost band.
            // Writing GWL_EXSTYLE alone does not undo that promotion.
            SetWindowPos(d.window, d.extended & WS_EX_TOPMOST ? HWND_TOPMOST : HWND_NOTOPMOST, r.left, r.top,
                         r.right - r.left, r.bottom - r.top,
                         SWP_FRAMECHANGED | SWP_NOACTIVATE | (d.style & WS_VISIBLE ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
        }
    } else {
        cancel_window(d.window);
        detach_window(d.window);
        DestroyWindow(d.window);
    }
    d.window = nullptr;
    d.borrowed = false;
}
bool setup_window(Destination& d, HWND source, const Placement& placement, bool focusable) {
    const auto& r = placement.destination;
    d.width = unsigned(r.right - r.left);
    d.height = unsigned(r.bottom - r.top);
    WindowTarget target;
    target.role = d.role;
    target.selection = d.role == Role::Touch;
    target.content = content_rect(d.width, d.height, native_touch_width, native_touch_height, placement.stretch);
    if (source && !(GetWindowLongPtrW(source, GWL_STYLE) & WS_CHILD) && GetWindowRect(source, &d.original) &&
        attach_native_window(source, target)) {
        d.borrowed = true;
        d.window = source;
        d.style = GetWindowLongPtrW(source, GWL_STYLE);
        d.extended = GetWindowLongPtrW(source, GWL_EXSTYLE);
        auto ex = d.extended & ~(WS_EX_WINDOWEDGE | WS_EX_CLIENTEDGE | WS_EX_STATICEDGE | WS_EX_DLGMODALFRAME |
                                 WS_EX_NOACTIVATE | WS_EX_TRANSPARENT);
        SetWindowLongPtrW(source, GWL_STYLE, (d.style & ~(WS_OVERLAPPEDWINDOW | WS_MINIMIZE | WS_MAXIMIZE)) | WS_POPUP);
        SetWindowLongPtrW(source, GWL_EXSTYLE, focusable ? ex : ex | WS_EX_NOACTIVATE);
        RECT client{};
        POINT origin{};
        if (SetWindowPos(source, HWND_TOP, r.left, r.top, d.width, d.height,
                         SWP_FRAMECHANGED | SWP_SHOWWINDOW | SWP_NOACTIVATE) &&
            GetClientRect(source, &client) && ClientToScreen(source, &origin) && origin.x == r.left &&
            origin.y == r.top && client.right == LONG(d.width) && client.bottom == LONG(d.height) &&
            IsWindowVisible(source))
            return true;
        release_window(d);
    }
    if (source)
        log("Routed %s: native HWND %p unavailable, trying dedicated window", role_name(d.role), source);
    d.window = create_destination_window(d.role, focusable, r);
    if (!d.window)
        return false;
    attach_window(d.window, target);
    return true;
}
bool create_destination_chain(IDirect3DDevice9Ex* device, Destination& destination, bool cadence, std::string& error) {
    D3DPRESENT_PARAMETERS parameters{};
    parameters.BackBufferWidth = destination.width;
    parameters.BackBufferHeight = destination.height;
    parameters.BackBufferFormat = D3DFMT_X8R8G8B8;
    parameters.BackBufferCount = 1;
    parameters.MultiSampleType = D3DMULTISAMPLE_NONE;
    parameters.SwapEffect = D3DSWAPEFFECT_DISCARD;
    parameters.hDeviceWindow = destination.window;
    parameters.Windowed = TRUE;
    parameters.EnableAutoDepthStencil = FALSE;
    parameters.PresentationInterval = cadence ? D3DPRESENT_INTERVAL_ONE : D3DPRESENT_INTERVAL_IMMEDIATE;
    const HRESULT hr = device->CreateAdditionalSwapChain(&parameters, &destination.chain);
    if (FAILED(hr) || !destination.chain) {
        char text[256];
        sprintf_s(text, "%s destination swapchain failed: %s (windowed presentation is required)",
                  role_name(destination.role), hresult_text(hr));
        error = text;
        destination.chain = nullptr;
        return false;
    }
    destination.cadence = cadence;
    return true;
}
void prepare_game_outputs(const std::array<IDirect3DSurface9*, role_count>& sources) {
    std::string table_error;
    if (!detail::validate_role_table(table_error)) {
        if (!state.blocked)
            log("Routed outputs waiting for four unique native role slots: %s", table_error.c_str());
        state.blocked = true;
        return;
    }
    state.blocked = false;
    IDirect3DDevice9Ex* native_device = nullptr;
    for (auto* surface : sources) {
        if (!surface)
            continue;
        IDirect3DDevice9* base = nullptr;
        if (FAILED(surface->GetDevice(&base)) || !base)
            continue;
        IDirect3DDevice9Ex* extended = nullptr;
        const HRESULT hr = base->QueryInterface(__uuidof(IDirect3DDevice9Ex), reinterpret_cast<void**>(&extended));
        base->Release();
        if (SUCCEEDED(hr) && extended) {
            native_device = extended;
            break;
        }
    }
    if (!native_device) {
        log("ERROR: routed sources expose no native D3D9Ex device; outputs stay off");
        return;
    }
    std::vector<MonitorInfo> monitors = enumerate_monitors();
    state.inventory_signature = inventory_signature(monitors);
    state.last_scan = now_seconds();
    Resolution resolution;
    resolve(config(), monitors, resolution);
    for (const auto& line : resolution.log)
        log("Output inventory: %s", line.c_str());
    std::string prepare_error;
    if (!detail::prepare(native_device, resolution, prepare_error))
        log("ERROR: routed presentation not prepared: %s", prepare_error.c_str());
    native_device->Release();
}
LRESULT WINAPI input_wndproc_hook(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    // Selection input is only authorized from the fixed-extent bridge. The
    // native source windows stay usable for keyboard, close and lifecycle
    // messages, and a rejected WM_TOUCH handle is closed exactly once here.
    if (!native_input_allowed(window, message)) {
        if (message == WM_TOUCH)
            CloseTouchInputHandle(reinterpret_cast<HTOUCHINPUT>(lparam));
        return 0;
    }
    return state.original_input_wndproc ? state.original_input_wndproc(window, message, wparam, lparam) : 0;
}
uintptr_t __fastcall acquire_hook() {
    // Destinations must not exist while the game re-binds swapchains: an extra
    // chain on the same device shifts GetSwapChain indices.
    if (requested())
        detail::release();
    const uintptr_t result = state.original_acquire ? state.original_acquire() : 0;
    state.blocked = false;
    return result;
}
int64_t __fastcall output_init_hook(int64_t params, int slot) {
    const int64_t result = state.original_output_init ? state.original_output_init(params, slot) : -1;
    if (result >= 0) {
        try {
            detail::apply_source_contract(params, slot);
        } catch (...) {
            log("ERROR: routed source contract enforcement failed");
        }
    }
    return result;
}
int64_t __fastcall release_hook() {
    // The game is about to free its presentation objects (rebuild or terminal
    // cleanup): drop destinations and held contacts first.
    try {
        on_before_release();
    } catch (...) {
        log("ERROR: routed release handling failed");
    }
    return state.original_release ? state.original_release() : 0;
}
} // namespace

namespace detail {
bool expected_source_size(Role role, unsigned& width, unsigned& height) {
    switch (role) {
    case Role::Main:
        width = routing_layout::main_logical_width;
        height = routing_layout::main_logical_height;
        return true;
    case Role::Left:
    case Role::Right:
        width = routing_layout::side_width;
        height = routing_layout::side_height;
        return true;
    case Role::Touch:
        width = routing_layout::touch_width;
        height = routing_layout::touch_height;
        return true;
    }
    return false;
}
void apply_source_contract(int64_t params, int slot) {
    if (!requested() || !game || !params)
        return;
    const auto& profile = target::get();
    auto table = *reinterpret_cast<const int* const*>(at(profile.routing.role_table));
    if (!table)
        return;
    int role = -1;
    for (unsigned index = 0; index < role_count; ++index) {
        if (table[index] == slot) {
            role = int(index);
            break;
        }
    }
    if (role < 0)
        return;
    unsigned width = 0, height = 0;
    if (!expected_source_size(Role(unsigned(role)), width, height))
        return;
    auto* presentation = reinterpret_cast<D3DPRESENT_PARAMETERS*>(params);
    if (presentation->BackBufferWidth != width || presentation->BackBufferHeight != height) {
        log("Routed source %s slot %d: %ux%u follows the window client; restoring logical %ux%u",
            role_name(Role(unsigned(role))), slot, presentation->BackBufferWidth, presentation->BackBufferHeight, width,
            height);
        presentation->BackBufferWidth = width;
        presentation->BackBufferHeight = height;
    }
    // The native output initialisation also publishes the same client-derived
    // dimensions into the 56-byte record; depth allocation and canvas sizing
    // read them, so they must agree with the presentation parameters. The
    // vector grows one slot at a time here, so only this slot must exist.
    uint8_t* record = nullptr;
    std::string error;
    if (!read_record_slot(unsigned(slot), record, error)) {
        log("WARNING: routed source %s slot %d is not in the published record vector: %s",
            role_name(Role(unsigned(role))), slot, error.c_str());
        return;
    }
    auto* record_width = reinterpret_cast<unsigned*>(record + routing_layout::record_width);
    auto* record_height = reinterpret_cast<unsigned*>(record + routing_layout::record_height);
    if (*record_width != width || *record_height != height) {
        log("Routed source %s slot %d: record %ux%u -> %ux%u", role_name(Role(unsigned(role))), slot, *record_width,
            *record_height, width, height);
        *record_width = width;
        *record_height = height;
    }
    // Keep enabled HWNDs available until we know which ones can present.
    if (!config().routes[role].enabled)
        if (HWND window = *reinterpret_cast<HWND*>(record + routing_layout::record_window))
            ShowWindow(window, SW_HIDE);
}
bool read_game_sources(std::array<IDirect3DSurface9*, role_count>& sources, std::string& error) {
    sources.fill(nullptr);
    if (!game) {
        error = "game module is not loaded";
        return false;
    }
    const auto& profile = target::get();
    auto table = *reinterpret_cast<const int* const*>(at(profile.routing.role_table));
    if (!table) {
        error = "role table is not published";
        return false;
    }
    RecordVector vector;
    if (!read_record_vector(vector, error))
        return false;
    bool any = false;
    for (unsigned index = 0; index < role_count; ++index) {
        const int slot = table[index];
        if (slot == routing_layout::slot_absent)
            continue;
        if (slot < 0 || unsigned(slot) >= vector.count) {
            error = "role slot is out of range";
            continue;
        }
        auto record = vector.begin + size_t(slot) * routing_layout::record_stride;
        auto wrapper = *reinterpret_cast<uint8_t* const*>(record + routing_layout::record_target);
        if (!wrapper)
            continue;
        auto surface = *reinterpret_cast<IDirect3DSurface9**>(wrapper + routing_layout::render_target_surface);
        if (!surface)
            continue;
        sources[index] = surface;
        any = true;
    }
    if (!any) {
        error = "no role exposes a native source surface";
        return false;
    }
    return true;
}
bool validate_role_table(std::string& error) {
    error.clear();
    if (!game) {
        error = "game module is not loaded";
        return false;
    }
    const auto& profile = target::get();
    auto table = *reinterpret_cast<const int* const*>(at(profile.routing.role_table));
    if (!table) {
        error = "role table is not published";
        return false;
    }
    RecordVector vector;
    if (!read_record_vector(vector, error))
        return false;
    if (vector.count != role_count) {
        // The routed path requires the game's four native output records; a
        // partial topology cannot be presented as four independent routes.
        error = "the game must expose exactly four native output records";
        return false;
    }
    std::array<int, role_count> slots{};
    unsigned present = 0;
    for (unsigned index = 0; index < role_count; ++index) {
        const int slot = table[index];
        slots[index] = slot;
        if (slot == routing_layout::slot_absent)
            continue;
        if (slot < 0 || unsigned(slot) >= vector.count) {
            error = "role slot is out of range";
            return false;
        }
        ++present;
    }
    for (unsigned first = 0; first < role_count; ++first) {
        if (slots[first] == routing_layout::slot_absent)
            continue;
        for (unsigned second = first + 1; second < role_count; ++second)
            if (slots[second] == slots[first]) {
                error = "role slots are not unique";
                return false;
            }
    }
    if (present != role_count) {
        error = "a native output role is absent from the role table";
        return false;
    }
    return true;
}
bool prepare(IDirect3DDevice9Ex* native_device, const Resolution& resolution, std::string& error,
             const SourceWindows& windows) {
    error.clear();
    if (!native_device) {
        error = "no native device";
        return false;
    }
    SourceWindows sources = windows;
    if (game) {
        if (!read_source_windows(sources, error))
            return false;
        set_game_window(sources[size_t(Role::Main)]);
    }
    if (state.prepared && state.device == native_device && state.windows == sources &&
        same_resolution(state.resolution, resolution))
        return true;
    const ScopedDpiAwareness dpi;
    // Hold a strong reference across release(): the caller may pass the same
    // device that release() is about to drop (dirty re-resolve path).
    native_device->AddRef();
    release();
    state.device = native_device;
    state.resolution = resolution;
    state.windows = sources;
    state.prepared = true; // a deliberate all-off configuration is a valid mode.
    ensure_input_bridge();
    Resolution viable = resolution;
    for (unsigned index = 0; index < role_count; ++index) {
        auto& d = state.destinations[index];
        d = Destination{};
        d.role = Role(index);
        const HWND source = sources[index];
        if (!resolution.routed[index])
            continue;
        // A Spice configuration may map multiple records onto a single HWND.
        // Never move or hide a window already assigned to another output.
        const HWND candidate = source && !owns_window(source) ? source : nullptr;
        if (!setup_window(d, candidate, resolution.placement[index], d.role == cadence_role(resolution))) {
            viable.routed[index] = false;
            log("ERROR: routed %s destination window failed: %lu", role_name(d.role), GetLastError());
        }
    }
    // Create the common focus device first. If that fails we can re-elect
    // focus without touching any working fullscreen devices.
    HWND focus = nullptr;
    while (viable.routed_count()) {
        const Role role = cadence_role(viable);
        const auto index = size_t(role);
        auto& d = state.destinations[index];
        const bool cadence = !focus;
        auto placement = resolution.placement[index];
        bool desktop_retry = false;
        viable.routed[index] = false;
        for (;;) {
            const auto style = GetWindowLongPtrW(d.window, GWL_EXSTYLE);
            SetWindowLongPtrW(d.window, GWL_EXSTYLE,
                              cadence ? style & ~LONG_PTR(WS_EX_NOACTIVATE) : style | WS_EX_NOACTIVATE);
            if (placement.mode == OutputMode::Exclusive) {
                d.exclusive = std::make_unique<ExclusiveOutput>();
                if (d.exclusive->create(native_device, d.window, focus ? focus : d.window, resolution.monitor[index],
                                        d.width, d.height, placement.refresh, cadence, error)) {
                    d.chain = d.exclusive->chain();
                    d.chain->AddRef();
                    d.cadence = cadence;
                } else {
                    d.exclusive.reset();
                }
            } else {
                create_destination_chain(native_device, d, cadence, error);
            }
            if (d.chain) {
                if (cadence)
                    focus = d.window;
                log("Routed %s: window %p %ux%u at %ld,%ld cadence=%d owner=%s", role_name(role), d.window, d.width,
                    d.height, placement.destination.left, placement.destination.top, int(cadence),
                    d.borrowed ? "game" : "plugin");
                break;
            }
            log("ERROR: routed %s (%s HWND): %s", role_name(role), d.borrowed ? "game" : "plugin", error.c_str());
            const bool retry = d.borrowed;
            release_window(d);
            if (retry && setup_window(d, nullptr, placement, cadence)) {
                log("Retrying %s on a dedicated window with the same presentation mode", role_name(role));
                continue;
            }
            // A custom mode can be unavailable on another PC. Keep the
            // selected adapter and exclusive presentation, including vsync.
            const RECT desktop = resolution.monitor[index].desktop;
            if (role != Role::Main || placement.mode != OutputMode::Exclusive || desktop_retry ||
                IsRectEmpty(&desktop) || (!placement.refresh && EqualRect(&desktop, &placement.destination)))
                break;
            desktop_retry = true;
            placement.destination = desktop;
            placement.refresh = 0;
            log("Retrying main in exclusive fullscreen at the selected monitor's desktop mode");
            if (!setup_window(d, sources[index], placement, cadence))
                break;
        }
    }
    for (const auto source : sources)
        if (source && !owns_window(source))
            ShowWindow(source, SW_HIDE);
    if (!focus && resolution.routed_count()) {
        log("ERROR: no requested display could present. Check the output errors above.");
        if (routed_mode()) {
            const int choice =
                MessageBoxW(nullptr,
                            L"None of the selected displays could start. Check gd-arena-fix.log beside the DLL.\n"
                            L"Retry display initialization? Cancel leaves routing suspended until a display change.",
                            L"GD Arena Fix", MB_RETRYCANCEL | MB_ICONERROR | MB_SETFOREGROUND);
            if (choice == IDRETRY) {
                release();
                error = "display initialization retry requested";
                return false;
            }
        }
    }
    if (routed_mode() && focus && IsWindowVisible(focus))
        SetForegroundWindow(focus); // keyboard and Alt+F4 keep working through the output window.
    // Fullscreen mode switches generate WM_DISPLAYCHANGE. Snapshot the final
    // inventory so our own switch does not cause an endless destroy/recreate.
    state.inventory_signature = inventory_signature(enumerate_monitors());
    state.last_scan = now_seconds();
    state.last_rebuild = state.last_scan;
    return true;
}
void release() {
    const ScopedDpiAwareness dpi;
    // A held contact must be released before its window (and the device it
    // reports into) goes away.
    for (auto& destination : state.destinations) {
        if (!destination.window)
            continue;
        cancel_window(destination.window);
        if (destination.chain) {
            destination.chain->Release();
            destination.chain = nullptr;
        }
        destination.exclusive.reset();
    }
    // D3D also subclasses the focus window. Release every fullscreen device
    // before unhooking or restoring a game window, or destroying our own.
    for (auto& destination : state.destinations)
        release_window(destination);
    if (state.device) {
        state.device->Release();
        state.device = nullptr;
    }
    state.prepared = false;
    state.pending_count = 0;
    state.resolution = Resolution{};
    state.windows = {};
}
bool prepared() {
    return state.prepared;
}
Role cadence_role(const Resolution& resolution) {
    constexpr Role order[]{Role::Main, Role::Touch, Role::Left, Role::Right};
    for (Role role : order)
        if (resolution.routed[size_t(role)])
            return role;
    return Role::Main;
}
FrameResult copy(const std::array<IDirect3DSurface9*, role_count>& sources, const Resolution& resolution) {
    FrameResult result;
    state.pending_count = 0;
    if (!state.prepared || !state.device)
        return result;
    pump_window_messages();
    for (unsigned index = 0; index < role_count; ++index) {
        auto& destination = state.destinations[index];
        if (!destination.chain || !resolution.routed[index])
            continue;
        IDirect3DSurface9* source = sources[index];
        if (!source)
            continue;
        if (destination.exclusive) {
            D3DSURFACE_DESC description{};
            HRESULT hr = source->GetDesc(&description);
            if (SUCCEEDED(hr)) {
                const RECT content = content_rect(destination.width, destination.height, description.Width,
                                                  description.Height, resolution.placement[index].stretch);
                hr = destination.exclusive->copy(state.device, source, content);
            }
            if (hr != S_OK) {
                if (FAILED(hr) && hr != E_PENDING) {
                    report_failure(destination, "exclusive copy", hr);
                    result.failed++;
                }
                continue;
            }
            state.pending[state.pending_count++] = &destination;
            result.copied++;
            continue;
        }
        IDirect3DSurface9* target = nullptr;
        HRESULT step = destination.chain->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &target);
        if (FAILED(step) || !target) {
            report_failure(destination, "GetBackBuffer", step);
            result.failed++;
            continue;
        }
        D3DSURFACE_DESC description{};
        step = source->GetDesc(&description);
        if (FAILED(step)) {
            target->Release();
            report_failure(destination, "source GetDesc", step);
            result.failed++;
            continue;
        }
        const RECT content = content_rect(destination.width, destination.height, description.Width, description.Height,
                                          resolution.placement[index].stretch);
        // ColorFill neither binds the surface nor touches viewport/scissor
        // state; a destination chain backbuffer is never bound by the game.
        step = state.device->ColorFill(target, nullptr, D3DCOLOR_XRGB(0, 0, 0));
        if (SUCCEEDED(step))
            step = state.device->StretchRect(source, nullptr, target, &content, D3DTEXF_LINEAR);
        target->Release();
        if (FAILED(step)) {
            report_failure(destination, "copy", step);
            result.failed++;
            continue;
        }
        state.pending[state.pending_count++] = &destination;
        result.copied++;
    }
    return result;
}
FrameResult present_copies() {
    FrameResult result;
    // Every copy for the frame is done before any present. Auxiliary routes
    // present immediately; the single cadence route presents last so its vsync
    // does not delay the others.
    for (unsigned pass = 0; pass < 2; ++pass) {
        for (unsigned index = 0; index < state.pending_count; ++index) {
            auto* destination = state.pending[index];
            if ((pass == 0) == destination->cadence)
                continue;
            const HRESULT hr = destination->exclusive
                                   ? destination->exclusive->present()
                                   : destination->chain->Present(nullptr, nullptr, nullptr, nullptr, 0);
            if (FAILED(hr)) {
                report_failure(*destination, "Present", hr);
                result.failed++;
                continue;
            }
            if (displayed(hr)) {
                if (destination->first_present) {
                    log("First routed %s present: HWND=%p mode=%s owner=%s", role_name(destination->role),
                        destination->window, destination->exclusive ? "exclusive" : "borderless",
                        destination->borrowed ? "game" : "plugin");
                    destination->first_present = false;
                }
                result.presented++;
            }
            if (destination->cadence && displayed(hr))
                result.cadence = true;
        }
    }
    if (!result.cadence)
        bounded_wait(result);
    return result;
}
FrameResult present(const std::array<IDirect3DSurface9*, role_count>& sources, const Resolution& resolution) {
    FrameResult result = copy(sources, resolution);
    const FrameResult presented = present_copies();
    result.presented = presented.presented;
    result.cadence = presented.cadence;
    result.waited = presented.waited;
    result.failed += presented.failed;
    return result;
}
HWND destination_window(Role role) {
    return state.destinations[size_t(role)].window;
}
IDirect3DSwapChain9* destination_chain(Role role) {
    return state.destinations[size_t(role)].chain;
}
} // namespace detail

bool routed_mode() {
    return requested() && state.installed;
}
bool active() {
    return routed_mode() && state.prepared && !state.blocked;
}
bool suppress_legacy_compose() {
    return routed_mode();
}
bool suppress_side_patches() {
    return requested();
}
void notify_display_change() {
    state.dirty = true;
}
FrameResult present_frame() {
    FrameResult result;
    if (!routed_mode())
        return result;
    if (!state.source_available) {
        pump_window_messages();
        bounded_wait(result);
        return result;
    }
    // Re-resolve on the owning (device) thread. WM_DISPLAYCHANGE sets the dirty
    // flag; a periodic inventory scan is the fallback so a reconnection is
    // noticed even when routing started with no destination window at all.
    const double now = now_seconds();
    bool rebuild = false;
    for (const auto& destination : state.destinations)
        rebuild |= destination.exclusive && destination.exclusive->needs_rebuild();
    // Alt+Tab alone returns OCCLUDED and does not recreate devices. Recover
    // actual mode/device changes on the owning thread, with a bounded retry
    // rate and only while this process is foreground.
    DWORD foreground_process = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &foreground_process);
    if (rebuild && state.device && now - state.last_rebuild >= 1.0 && foreground_process == GetCurrentProcessId()) {
        IDirect3DDevice9Ex* source_device = state.device;
        source_device->AddRef();
        detail::release();
        Resolution resolution;
        resolve(config(), enumerate_monitors(), resolution);
        std::string error;
        if (!detail::prepare(source_device, resolution, error))
            log("ERROR: exclusive output recovery failed: %s", error.c_str());
        source_device->Release();
    }
    const bool scan = state.prepared && state.device && (!state.last_scan || now - state.last_scan >= 2.0);
    if (scan)
        state.last_scan = now;
    if ((state.dirty || scan) && state.prepared && state.device) {
        state.dirty = false;
        std::vector<MonitorInfo> monitors = enumerate_monitors();
        const std::wstring signature = inventory_signature(monitors);
        if (signature != state.inventory_signature) {
            state.inventory_signature = signature;
            Resolution resolution;
            resolve(config(), monitors, resolution);
            if (!same_resolution(state.resolution, resolution)) {
                for (const auto& line : resolution.log)
                    log("Output re-resolve: %s", line.c_str());
                std::string error;
                if (!detail::prepare(state.device, resolution, error))
                    log("ERROR: routed presentation not re-prepared: %s", error.c_str());
            }
        }
    }
    if (state.blocked && now - state.last_rebuild < 1.0) {
        ensure_input_bridge();
        pump_window_messages();
        bounded_wait(result);
        return result;
    }
    std::array<IDirect3DSurface9*, role_count> sources{};
    std::string error;
    if (!detail::read_game_sources(sources, error)) {
        if (!state.sources_reported) {
            state.sources_reported = true;
            log("ERROR: routed sources unavailable: %s", error.c_str());
        }
        pump_window_messages();
        bounded_wait(result);
        return result;
    }
    if (!detail::prepared()) {
        // Initial boot and ResetEx can publish the role table after acquisition.
        // Create visible chains only once a real frame supplies the source surfaces.
        try {
            prepare_game_outputs(sources);
        } catch (...) {
            detail::release();
            log("ERROR: could not initialize routed destinations from the published frame");
        }
        if (!detail::prepared()) {
            state.blocked = true;
            state.last_rebuild = now;
            pump_window_messages();
            bounded_wait(result);
            return result;
        }
    }
    state.sources_reported = false;
    Microsoft::WRL::ComPtr<IDirect3DSurface9> composite;
    if (state.destinations[size_t(Role::Main)].chain) {
        auto& main = sources[size_t(Role::Main)];
        const auto& dest = state.destinations[size_t(Role::Main)];
        composite.Attach(present_routed_overlay(state.device, main, dest.window, dest.width, dest.height,
                                                state.resolution.placement[size_t(Role::Main)].stretch));
        if (composite)
            main = composite.Get();
    }
    return detail::present(sources, state.resolution);
}
std::vector<HookRequest> hook_requests() {
    if (!requested() || !game)
        return {};
    const auto& profile = target::get();
    const auto require = [](const target::Site& site) {
        if (memcmp(at(site.address), site.signature.storage.data(), site.signature.length) != 0)
            throw std::runtime_error("output routing signature mismatch; no routing hooks installed");
    };
    require(profile.routing.acquire);
    require(profile.routing.output_init);
    require(profile.routing.input_wndproc);
    require(profile.routing.input_touch);
    require(profile.routing.rebuild);
    require(profile.routing.release_presentation);
    require(profile.routing.teardown);
    // The auxiliary-chain guard depends on the exact acquisition call site:
    // `call qword ptr [rax+70h]` (GetSwapChain, vtable slot 14) on the game
    // device object loaded immediately before it.
    const auto* call = static_cast<const uint8_t*>(at(profile.routing.acquire_get_swapchain_return)) - 3;
    if (call[0] != 0xff || call[1] != 0x50 || call[2] != 0x70)
        throw std::runtime_error("native acquisition GetSwapChain call site changed");
    const auto* device_load = static_cast<const uint8_t*>(at(profile.routing.acquire_get_swapchain_return)) - 21;
    if (device_load[0] != 0x48 || device_load[1] != 0x8b || device_load[2] != 0x0d)
        throw std::runtime_error("native acquisition no longer loads the game device object");
    int32_t slot_offset = 0;
    memcpy(&slot_offset, device_load + 3, sizeof(slot_offset));
    if (reinterpret_cast<uintptr_t>(device_load + 7) + slot_offset !=
        reinterpret_cast<uintptr_t>(at(profile.routing.device_object)))
        throw std::runtime_error("native acquisition does not read the game device object");
    std::vector<HookRequest> requests;
    requests.push_back({at(profile.routing.acquire.address), reinterpret_cast<void*>(acquire_hook),
                        reinterpret_cast<void**>(&state.original_acquire)});
    requests.push_back({at(profile.routing.output_init.address), reinterpret_cast<void*>(output_init_hook),
                        reinterpret_cast<void**>(&state.original_output_init)});
    requests.push_back({at(profile.routing.input_wndproc.address), reinterpret_cast<void*>(input_wndproc_hook),
                        reinterpret_cast<void**>(&state.original_input_wndproc)});
    requests.push_back({at(profile.routing.release_presentation.address), reinterpret_cast<void*>(release_hook),
                        reinterpret_cast<void**>(&state.original_release)});
    return requests;
}
void on_hooks_enabled() {
    state.installed = true;
    // The bridge exists even with no destination so display-change broadcasts
    // can trigger a re-resolve when all routes were missing at startup.
    ensure_input_bridge();
    log("Output routing installed: presentation owns the native acquisition and output-init seams");
}
void on_device_ready() {
    state.source_available = true;
    state.blocked = false;
    state.sources_reported = false;
    state.dirty = false;
    state.last_wake = 0;
}
void on_before_release() {
    detail::release();
    set_game_window(nullptr);
}
void on_before_reset() {
    state.source_available = false;
    on_before_release();
}
bool reject_auxiliary_chain(uintptr_t return_address, unsigned index) {
    if (!routed_mode() || index == 0 || !game)
        return false;
    return return_address == reinterpret_cast<uintptr_t>(at(target::get().routing.acquire_get_swapchain_return));
}
void shutdown() {
    detail::release();
    state.installed = false;
    if (state.timer) {
        CloseHandle(state.timer);
        state.timer = nullptr;
    }
}
} // namespace gd::routing
