#pragma once
#include "game_profile.h"

namespace gd::navigation::fast_login {
namespace layout = target::layout::login;

// Only advance presentation clocks. Keep the final native tick so the
// dispatcher still runs its exit handler, including for "Skip" panels.
inline void finish(int& remaining, int maximum) {
    if (remaining > 1 && remaining <= maximum)
        remaining = 1;
}
inline void advance(int& age, int threshold) {
    if (age >= 0 && age < threshold)
        age = threshold;
}
inline int& counter(uint8_t* base, size_t offset) {
    return *reinterpret_cast<int*>(base + offset);
}

// 3C7FE0 has its own state machine inside payment step 18. Its selection
// countdown, authentication and outstanding requests are separate fields.
inline void plan(uint8_t* ui) {
    auto& age = counter(ui, layout::plan_age);
    switch (counter(ui, layout::plan_step)) {
    case 5:
        // Check-in success. Frame 20 sets the native movie labels.
        if (ui[layout::checked_in] == 1)
            advance(age, age <= 20 ? 20 : 301);
        break;
    case 8:
        advance(age, 61); // unlock touch input without selecting a row
        break;
    case 15:
    case 17:
        if (ui[layout::paid] == 1)
            advance(age, 181);
        break;
    case 18:
        advance(age, 31); // close after cancellation
        break;
    }
}

// Each player has just one active callback (2400F0). Inactive callbacks
// retain their previous step, so never key a write off a panel ID alone.
template <class Resolve> void update(uint8_t* owner, const target::Profile& p, Resolve resolve) {
    switch (counter(owner, layout::phase)) {
    case 7:
        advance(counter(owner, layout::session_intro), 60);
        return;
    case 10:
        advance(counter(owner, layout::session_board), 16);
        return;
    case 19:
        advance(counter(owner, layout::caution_age), 240);
        return;
    case 5:
        break;
    default:
        return;
    }
    const int count = counter(owner, layout::players);
    if (count < 1 || count > 2)
        return;
    for (int i = 0; i < count; ++i) {
        auto* player = owner + i * layout::player_stride;
        const auto value = [&](uintptr_t va) -> int& { return *static_cast<int*>(resolve(va)); };
        switch (player[layout::dispatcher]) {
        case 3: { // Card verified and optional card information
            const auto step = p.card_check_step + i * layout::card_stride;
            if (value(step) == 9 || value(step) == 10)
                finish(value(step - 4), value(step) == 9 ? 180 : 4800);
            break;
        }
        case 7: { // Successful registration
            const auto step = p.registration_step + i * layout::registration_stride;
            if (value(step) == 8)
                finish(value(step - 4), 180);
            break;
        }
        case 8: { // PIN accepted, including the route to an agreement
            const auto step = p.pin_step + i * layout::pin_stride;
            if (value(step) == 10 || value(step) == 14)
                finish(value(step - 4), 220);
            break;
        }
        case 9: { // Player board only. Step 13 reports failed data retrieval.
            const auto step = p.board_step + i * layout::board_stride;
            if (value(step) == 12)
                finish(value(step + layout::board_time), 600);
            break;
        }
        case 10:
            finish(value(p.entry_confirm_ticks + i * sizeof(int)), 2400);
            break;
        case 14: {
            const auto step = p.entry_step_p1 + i * layout::payment_stride;
            switch (value(step)) {
            case 2:  // data received
            case 11: // pre-plan warning
            case 17: // plan intro
            case 22: // completed payment
                finish(value(step + layout::payment_time), 1200);
                break;
            case 16:
                advance(value(step + layout::free_age), 480);
                break;
            case 18:
                plan(player + layout::plan);
                break;
            case 27:
                if (value(p.login_notice_step) == 5)
                    advance(value(p.login_notice_step + 4), 900);
                break;
            }
            break;
        }
        }
    }
}
} // namespace gd::navigation::fast_login
