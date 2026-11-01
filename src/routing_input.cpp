#include "routing_input.h"
#include <map>
#include <memory>
#include <mutex>
#include <windowsx.h>

namespace gd::routing {
namespace {
constexpr wchar_t window_class[] = L"GdArenaFixOutput";
// Signature Windows stores in a promoted mouse message's extra info. Promoted
// messages are duplicates of a touch contact we already track, so they are
// dropped per message instead of by sticky state (which could swallow a real
// mouse gesture after a touch that produced no matching button-up).
constexpr LPARAM promotion_signature = 0xFF515700;
struct Context {
    WindowTarget target;
    TouchTracker tracker;
};
std::mutex contexts_lock;
// shared_ptr keeps a context alive across a window callback even if another
// thread detaches the window meanwhile.
std::map<HWND, std::shared_ptr<Context>> contexts;
NativeInputHandler override_handler = nullptr;
PromotionDetector promotion_override = nullptr;
HWND bridge = nullptr;
HWND game_hwnd = nullptr;

LRESULT CALLBACK output_window_proc(HWND, UINT, WPARAM, LPARAM);
std::shared_ptr<Context> find(HWND window) {
    std::lock_guard<std::mutex> guard(contexts_lock);
    const auto found = contexts.find(window);
    return found == contexts.end() ? nullptr : found->second;
}
void inject(HWND window, const std::shared_ptr<Context>& context, const InputUpdate& update) {
    (void)window;
    (void)context;
    if (update.event == InputEvent::None)
        return;
    // The bridge and the native handler must be measured in the same physical
    // (per-monitor) space it was created in.
    const ScopedDpiAwareness dpi;
    HWND target = input_bridge_window();
    if (!target)
        return;
    RECT client{};
    if (!GetClientRect(target, &client))
        return;
    // The bridge client is exactly the native extent, so the handler's
    // client-fraction normalisation reproduces the logical point exactly.
    LONG x = update.native.x;
    LONG y = update.native.y;
    if (x < 0)
        x = 0;
    if (y < 0)
        y = 0;
    if (x > client.right - 1)
        x = client.right - 1;
    if (y > client.bottom - 1)
        y = client.bottom - 1;
    UINT message = WM_LBUTTONUP;
    WPARAM flags = 0;
    if (update.event == InputEvent::Down) {
        message = WM_LBUTTONDOWN;
        flags = MK_LBUTTON;
    } else if (update.event == InputEvent::Move) {
        message = WM_MOUSEMOVE;
        flags = MK_LBUTTON;
    }
    if (NativeInputHandler handler = native_input_handler())
        handler(target, message, flags, MAKELPARAM(x, y));
}
bool handle_touch(HWND window, const std::shared_ptr<Context>& context, WPARAM wparam, LPARAM lparam) {
    const unsigned count = LOWORD(wparam);
    HTOUCHINPUT handle = reinterpret_cast<HTOUCHINPUT>(lparam);
    struct Closer {
        HTOUCHINPUT handle;
        ~Closer() {
            if (handle)
                CloseTouchInputHandle(handle);
        }
    } closer{handle};
    if (!count)
        return true;
    std::vector<TOUCHINPUT> inputs;
    try {
        inputs.resize(count);
    } catch (...) {
        return false;
    }
    if (!GetTouchInputInfo(handle, count, inputs.data(), sizeof(TOUCHINPUT)))
        return false;
    unsigned contact = context->tracker.tracking_touch() ? context->tracker.contact() : UINT_MAX;
    if (contact == UINT_MAX) {
        for (const auto& input : inputs) {
            if (input.dwFlags & TOUCHEVENTF_DOWN) {
                contact = input.dwID;
                break;
            }
        }
    }
    if (contact == UINT_MAX)
        return true;
    for (const auto& input : inputs) {
        if (input.dwID != contact)
            continue;
        POINT point{input.x / 100, input.y / 100};
        if (!ScreenToClient(window, &point))
            return true;
        InputUpdate update;
        if (input.dwFlags & TOUCHEVENTF_DOWN)
            update = context->tracker.touch_down(input.dwID, point);
        else if (input.dwFlags & TOUCHEVENTF_UP)
            update = context->tracker.touch_up(input.dwID, point);
        else if (input.dwFlags & TOUCHEVENTF_MOVE)
            update = context->tracker.touch_move(input.dwID, point);
        if (context->target.selection)
            inject(window, context, update);
        break;
    }
    return true;
}
bool register_class() {
    static bool registered = false;
    if (registered)
        return true;
    WNDCLASSEXW description{};
    description.cbSize = sizeof(description);
    description.style = CS_CLASSDC;
    description.lpfnWndProc = output_window_proc;
    description.hInstance = GetModuleHandleW(nullptr);
    description.hCursor = LoadCursorA(nullptr, IDC_ARROW);
    description.hbrBackground = nullptr;
    description.lpszClassName = window_class;
    if (!RegisterClassExW(&description) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        return false;
    registered = true;
    return true;
}
void forward_to_game(UINT message, WPARAM wparam, LPARAM lparam) {
    if (HWND target = game_window())
        PostMessageW(target, message, wparam, lparam);
}
LRESULT handle_message(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    const std::shared_ptr<Context> context = find(window);
    switch (message) {
    case WM_TOUCH:
        if (context && context->target.selection)
            handle_touch(window, context, wparam, lparam);
        else
            CloseTouchInputHandle(reinterpret_cast<HTOUCHINPUT>(lparam));
        return 0;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
    case WM_LBUTTONUP:
    case WM_MOUSEMOVE:
        if (!context || !context->target.selection)
            return 0;
        // Touch promotion duplicates a contact we already track. Drop the
        // promoted message itself; a real mouse gesture is never swallowed.
        if (mouse_message_promoted())
            return 0;
        {
            const POINT point{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
            // Capture first: a re-entrant WM_CAPTURECHANGED must not release a
            // contact that has not been recorded yet.
            const bool down = message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK;
            if (down)
                SetCapture(window);
            const InputUpdate update =
                context->tracker.mouse(down, message == WM_LBUTTONUP, message == WM_MOUSEMOVE, point);
            inject(window, context, update);
        }
        if (message == WM_LBUTTONUP)
            ReleaseCapture();
        return 0;
    case WM_CAPTURECHANGED:
        // Losing capture to ourselves is not a release; only a real transfer
        // ends the injected contact.
        if (context && context->target.selection && GetCapture() != window)
            inject(window, context, context->tracker.cancel());
        return 0;
    case WM_CANCELMODE:
        if (context && context->target.selection)
            inject(window, context, context->tracker.cancel());
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wparam) == WA_INACTIVE)
            cancel_all_selection();
        return 0;
    case WM_ACTIVATEAPP:
        if (!wparam)
            cancel_all_selection();
        return 0;
    case WM_KILLFOCUS:
        // The routed touch output never takes focus, so a focus loss on any
        // owned window must release the held touch contact.
        cancel_all_selection();
        return 0;
    case WM_KEYDOWN:
    case WM_KEYUP:
    case WM_SYSKEYDOWN:
    case WM_SYSKEYUP:
    case WM_CHAR:
    case WM_SYSCHAR:
        // Keyboard belongs to the game; the routed windows are presentation
        // surfaces and forward it to the native window.
        forward_to_game(message, wparam, lparam);
        return 0;
    case WM_DISPLAYCHANGE:
        // Monitor topology changed; the presenter re-resolves on the device
        // thread at the next frame.
        notify_display_change();
        return 0;
    case WM_DPICHANGED:
        // Owned geometry is physical pixels and re-resolved deliberately; the
        // suggested rect must not shrink a routed destination.
        notify_display_change();
        return 0;
    case WM_CLOSE:
        // Alt+F4 or a close request on a destination window must close the
        // game, not silently do nothing.
        forward_to_game(WM_CLOSE, 0, 0);
        return 0;
    case WM_DESTROY:
        if (context) {
            if (context->target.selection)
                inject(window, context, context->tracker.cancel());
            detach_window(window);
        }
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        BeginPaint(window, &paint);
        EndPaint(window, &paint);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_NCHITTEST:
        return HTCLIENT;
    default:
        break;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}
LRESULT CALLBACK output_window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    try {
        return handle_message(window, message, wparam, lparam);
    } catch (...) {
        // No exception may escape a window procedure. A WM_TOUCH handle is
        // owned by handle_touch (closed exactly once by its RAII guard), so the
        // fallback must never hand it to DefWindowProc again.
        if (message == WM_TOUCH)
            return 0;
        return DefWindowProcW(window, message, wparam, lparam);
    }
}
} // namespace

void TouchTracker::configure(const RECT& content, unsigned native_width, unsigned native_height) {
    content_ = content;
    native_width_ = native_width ? native_width : native_touch_width;
    native_height_ = native_height ? native_height : native_touch_height;
    pressed_ = false;
    touch_ = false;
    contact_ = 0;
    last_ = {0, 0};
}
InputUpdate TouchTracker::map(POINT client, bool clamp) const {
    InputUpdate update;
    POINT native{};
    if (map_pointer(content_, native_width_, native_height_, client, native)) {
        update.event = InputEvent::Move;
        update.native = native;
        return update;
    }
    if (!clamp)
        return update;
    POINT bounded{client.x < content_.left     ? content_.left
                  : client.x >= content_.right ? LONG(content_.right) - 1
                                               : client.x,
                  client.y < content_.top       ? content_.top
                  : client.y >= content_.bottom ? LONG(content_.bottom) - 1
                                                : client.y};
    if (map_pointer(content_, native_width_, native_height_, bounded, native)) {
        update.event = InputEvent::Move;
        update.native = native;
    }
    return update;
}
InputUpdate TouchTracker::mouse(bool down, bool up, bool moving, POINT client) {
    InputUpdate update;
    if (down) {
        if (pressed_)
            return update;
        const InputUpdate mapped = map(client, false);
        if (mapped.event != InputEvent::Move)
            return update;
        pressed_ = true;
        touch_ = false;
        last_ = mapped.native;
        update.event = InputEvent::Down;
        update.native = mapped.native;
        return update;
    }
    if (up) {
        if (!pressed_ || touch_)
            return update;
        const InputUpdate mapped = map(client, true);
        pressed_ = false;
        touch_ = false;
        update.event = InputEvent::Up;
        update.native = mapped.event == InputEvent::Move ? mapped.native : last_;
        return update;
    }
    if (moving) {
        if (!pressed_ || touch_)
            return update;
        const InputUpdate mapped = map(client, true);
        if (mapped.event != InputEvent::Move)
            return update;
        last_ = mapped.native;
        update.event = InputEvent::Move;
        update.native = mapped.native;
        return update;
    }
    return update;
}
InputUpdate TouchTracker::touch_down(unsigned contact, POINT client) {
    InputUpdate update;
    if (pressed_)
        return update;
    const InputUpdate mapped = map(client, false);
    if (mapped.event != InputEvent::Move)
        return update;
    pressed_ = true;
    touch_ = true;
    contact_ = contact;
    last_ = mapped.native;
    update.event = InputEvent::Down;
    update.native = mapped.native;
    return update;
}
InputUpdate TouchTracker::touch_move(unsigned contact, POINT client) {
    InputUpdate update;
    if (!pressed_ || !touch_ || contact != contact_)
        return update;
    const InputUpdate mapped = map(client, true);
    if (mapped.event != InputEvent::Move)
        return update;
    last_ = mapped.native;
    update.event = InputEvent::Move;
    update.native = mapped.native;
    return update;
}
InputUpdate TouchTracker::touch_up(unsigned contact, POINT client) {
    InputUpdate update;
    if (!pressed_ || !touch_ || contact != contact_)
        return update;
    const InputUpdate mapped = map(client, true);
    pressed_ = false;
    touch_ = false;
    update.event = InputEvent::Up;
    update.native = mapped.event == InputEvent::Move ? mapped.native : last_;
    return update;
}
InputUpdate TouchTracker::cancel() {
    InputUpdate update;
    if (!pressed_)
        return update;
    pressed_ = false;
    touch_ = false;
    update.event = InputEvent::Up;
    update.native = last_;
    return update;
}

void attach_window(HWND window, const WindowTarget& target) {
    if (!window)
        return;
    {
        std::lock_guard<std::mutex> guard(contexts_lock);
        auto context = contexts[window];
        if (!context) {
            context = std::make_shared<Context>();
            contexts[window] = context;
        }
        context->target = target;
        context->tracker.configure(target.content, target.native_width, target.native_height);
    }
    if (target.selection)
        RegisterTouchWindow(window, 0);
}
void cancel_all_selection() {
    std::vector<std::pair<HWND, std::shared_ptr<Context>>> selected;
    {
        std::lock_guard<std::mutex> guard(contexts_lock);
        for (const auto& entry : contexts)
            if (entry.second && entry.second->target.selection)
                selected.emplace_back(entry.first, entry.second);
    }
    for (const auto& entry : selected) {
        // A re-entrant destroy may have detached the window meanwhile.
        if (!owns_window(entry.first))
            continue;
        inject(entry.first, entry.second, entry.second->tracker.cancel());
    }
}
void cancel_window(HWND window) {
    const auto context = find(window);
    if (context && context->target.selection)
        inject(window, context, context->tracker.cancel());
}
void detach_window(HWND window) {
    std::lock_guard<std::mutex> guard(contexts_lock);
    contexts.erase(window);
}
bool owns_window(HWND window) {
    std::lock_guard<std::mutex> guard(contexts_lock);
    return contexts.find(window) != contexts.end();
}
void pump_window_messages() {
    // Dispatch owned messages in the physical space their windows were created
    // in; the previous thread context is restored on return.
    const ScopedDpiAwareness dpi;
    std::vector<HWND> windows;
    {
        std::lock_guard<std::mutex> guard(contexts_lock);
        windows.reserve(contexts.size());
        for (const auto& entry : contexts)
            windows.push_back(entry.first);
    }
    // A pending quit belongs to the game's loop: leave it queued and stop
    // pumping instead of absorbing it or spinning on it.
    MSG quit{};
    if (PeekMessageW(&quit, nullptr, WM_QUIT, WM_QUIT, PM_NOREMOVE))
        return;
    for (HWND window : windows) {
        MSG message{};
        // Filter by window handle: a NULL filter would remove the game's own
        // messages from this thread's queue.
        while (PeekMessageW(&message, window, 0, 0, PM_REMOVE)) {
            if (message.message == WM_QUIT) {
                // Posted while this pump was running: hand it back and stop.
                PostQuitMessage(int(message.wParam));
                return;
            }
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
}
HWND input_bridge_window() {
    if (bridge)
        return bridge;
    if (!register_class())
        return nullptr;
    // Created, measured and driven inside the same per-monitor context (see
    // inject()) so the handler's client-fraction normalisation is exact.
    const ScopedDpiAwareness dpi;
    bridge = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, window_class, L"GD routing input bridge", WS_POPUP, 0,
                             0, LONG(native_touch_width), LONG(native_touch_height), nullptr, nullptr,
                             GetModuleHandleW(nullptr), nullptr);
    if (!bridge)
        return nullptr;
    RECT client{};
    if (!GetClientRect(bridge, &client) || client.right != LONG(native_touch_width) ||
        client.bottom != LONG(native_touch_height))
        SetWindowPos(bridge, nullptr, 0, 0, LONG(native_touch_width), LONG(native_touch_height), SWP_NOZORDER);
    return bridge;
}
void set_game_window(HWND window) {
    game_hwnd = window;
}
HWND game_window() {
    return game_hwnd;
}
void set_native_input_handler(NativeInputHandler handler) {
    override_handler = handler;
}
NativeInputHandler native_input_handler() {
    if (override_handler)
        return override_handler;
    if (!game)
        return nullptr;
    return reinterpret_cast<NativeInputHandler>(at(target::get().routing.input_wndproc.address));
}
bool promoted_touch_extra(LPARAM extra) {
    // 0xFF515700 identifies a touch/pen promoted message; bit 0x08 (0x80 in the
    // low byte) is set only for touch, so pen promotion is left alone.
    const auto value = static_cast<uintptr_t>(extra);
    return (value & 0xFFFFFF00) == static_cast<uintptr_t>(promotion_signature) && (value & 0x80) != 0;
}
bool mouse_message_promoted() {
    if (promotion_override)
        return promotion_override();
    return promoted_touch_extra(GetMessageExtraInfo());
}
bool selection_message(UINT message) {
    // The native handler treats WM_LBUTTONDBLCLK as a press as well, so it is a
    // selection message and must be gated exactly like the other three.
    return message == WM_MOUSEMOVE || message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK ||
           message == WM_LBUTTONUP || message == WM_TOUCH;
}
bool native_input_allowed(HWND window, UINT message) {
    if (!selection_message(message))
        return true;
    // Only the fixed-extent bridge may drive the game's selection state; the
    // hidden native source windows (and any synthetic input Spice forwards
    // there) are rejected. Uses the cached handle: the gate must never create
    // a window from inside another window's message handler.
    return window != nullptr && window == bridge;
}
void ensure_input_bridge() {
    (void)input_bridge_window();
}
void set_promotion_detector(PromotionDetector detector) {
    promotion_override = detector;
}
bool register_output_windows() {
    return register_class();
}
} // namespace gd::routing
