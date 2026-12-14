#pragma once
#include "routing.h"

namespace gd::routing {
enum class InputEvent { None, Down, Move, Up };
struct InputUpdate {
    InputEvent event = InputEvent::None;
    POINT native{0, 0};
};
void send_native_pointer(const InputUpdate& update);

class TouchTracker {
  public:
    void configure(const RECT& c, unsigned nw, unsigned nh) {
        content_ = c, native_width_ = nw ? nw : native_touch_width, native_height_ = nh ? nh : native_touch_height;
        pressed_ = touch_ = false, contact_ = 0, last_ = {0, 0};
    }
    InputUpdate mouse(bool dn, bool up, bool mv, POINT pt) {
        return (!dn && !up && !mv) ? InputUpdate{}
                                   : update(dn   ? InputEvent::Down
                                            : up ? InputEvent::Up
                                                 : InputEvent::Move,
                                            pt, false);
    }
    InputUpdate touch_down(unsigned c, POINT pt) {
        return update(InputEvent::Down, pt, true, c);
    }
    InputUpdate touch_move(unsigned c, POINT pt) {
        return update(InputEvent::Move, pt, true, c);
    }
    InputUpdate touch_up(unsigned c, POINT pt) {
        return update(InputEvent::Up, pt, true, c);
    }
    InputUpdate cancel() {
        return pressed_ ? (pressed_ = touch_ = false, InputUpdate{InputEvent::Up, last_}) : InputUpdate{};
    }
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
    unsigned native_width_ = native_touch_width, native_height_ = native_touch_height, contact_ = 0;
    bool pressed_ = false, touch_ = false;
    POINT last_{0, 0};
};

struct WindowTarget {
    Role role = Role::Main;
    bool selection = false;
    RECT content{};
    unsigned native_width = native_touch_width, native_height = native_touch_height;
};
void attach_window(HWND window, const WindowTarget& target);
bool attach_native_window(HWND window, const WindowTarget& target);
bool detach_native_window(HWND window);
void cancel_window(HWND window);
void detach_window(HWND window);
bool owns_window(HWND window);
bool register_output_windows();
void pump_window_messages();
HWND input_bridge_window();
void ensure_input_bridge();
void cancel_all_selection();
bool native_input_allowed(HWND window, UINT message);
bool selection_message(UINT message);
void set_game_window(HWND window);
HWND game_window();
using NativeInputHandler = LRESULT(WINAPI*)(HWND, UINT, WPARAM, LPARAM);
void set_native_input_handler(NativeInputHandler handler);
NativeInputHandler native_input_handler();
bool promoted_touch_extra(LPARAM extra);
bool mouse_message_promoted();
using PromotionDetector = bool (*)();
void set_promotion_detector(PromotionDetector detector);
} // namespace gd::routing
