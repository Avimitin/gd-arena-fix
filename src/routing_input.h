#pragma once
#include "routing.h"

namespace gd::routing {
enum class InputEvent { None, Down, Move, Up };
struct InputUpdate {
    InputEvent event = InputEvent::None;
    POINT native{0, 0};
};
void send_native_pointer(const InputUpdate& update);

// Touch/mouse contact state for one routed destination window. The window is
// borderless, so `content` is already in client (and backbuffer) space.
// Only one contact drives the game at a time: the native handler keeps a
// single pointer state, and forwarding a second contact would move or release
// the first one.
class TouchTracker {
  public:
    void configure(const RECT& content, unsigned native_width, unsigned native_height);
    InputUpdate mouse(bool down, bool up, bool moving, POINT client);
    InputUpdate touch_down(unsigned contact, POINT client);
    InputUpdate touch_move(unsigned contact, POINT client);
    InputUpdate touch_up(unsigned contact, POINT client);
    // Focus loss, capture loss, route teardown or window destruction.
    InputUpdate cancel();
    bool pressed() const {
        return pressed_;
    }
    bool tracking_touch() const {
        return touch_;
    }
    unsigned contact() const {
        return contact_;
    }
    unsigned native_width() const {
        return native_width_;
    }
    unsigned native_height() const {
        return native_height_;
    }

  private:
    InputUpdate update(InputEvent event, POINT client, bool touch, unsigned contact = 0);
    InputUpdate map(POINT client, bool clamp) const;
    RECT content_{};
    unsigned native_width_ = native_touch_width, native_height_ = native_touch_height;
    bool pressed_ = false;
    bool touch_ = false;
    unsigned contact_ = 0;
    POINT last_{0, 0};
};

// Destination window plumbing. Every routed window is owned by the mod and
// created on the device thread; its queue is pumped from present_frame().
struct WindowTarget {
    Role role = Role::Main;
    bool selection = false; // only the routed touch output injects selection input
    RECT content{};
    unsigned native_width = native_touch_width, native_height = native_touch_height;
};
void attach_window(HWND window, const WindowTarget& target);
// Injects a release for a held contact before the window or its device goes
// away; safe to call at any time.
void cancel_window(HWND window);
void detach_window(HWND window);
bool owns_window(HWND window);
bool register_output_windows();
void pump_window_messages();
// Hidden fixed-extent window used as the hWnd for injected native input. Its
// client is exactly native_touch_width x native_touch_height, so the native
// handler's client-fraction normalisation is the identity and no rounding can
// move the logical coordinate. The bridge is also the top-level window that
// receives WM_DISPLAYCHANGE broadcasts while routing has no destinations.
HWND input_bridge_window();
void ensure_input_bridge();
// Releases every held selection contact (application deactivation, focus loss,
// route teardown). Idempotent and safe against re-entrant destruction.
void cancel_all_selection();
// True when the native input handler may process `message` for `window`. In
// routed mode selection messages (mouse/touch) are only authorized from the
// input bridge; keyboard, close and lifecycle messages always pass through.
bool native_input_allowed(HWND window, UINT message);
bool selection_message(UINT message);
// The game's own window; keyboard, close and diagnostics keep working through
// it while the native output windows are hidden.
void set_game_window(HWND window);
HWND game_window();
// Production resolves the verified native handler from the profile; tests
// substitute a recording handler so the whole path can be exercised.
using NativeInputHandler = LRESULT(WINAPI*)(HWND, UINT, WPARAM, LPARAM);
void set_native_input_handler(NativeInputHandler handler);
NativeInputHandler native_input_handler();
// Touch promotion is identified per message: the documented signature plus the
// touch bit, so pen promotion is not mistaken for a touch duplicate.
bool promoted_touch_extra(LPARAM extra);
bool mouse_message_promoted();
// Test seam: production detects the touch-promotion signature in the message
// extra info; the fixture substitutes the detector so the branch can be
// exercised deterministically.
using PromotionDetector = bool (*)();
void set_promotion_detector(PromotionDetector detector);
} // namespace gd::routing
