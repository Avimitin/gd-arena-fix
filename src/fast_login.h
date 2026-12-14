#pragma once
#include "game_profile.h"

namespace gd::navigation::fast_login {
namespace L = target::layout::login;
inline void finish(int& rem, int mx) {
    (void)(rem > 1 && rem <= mx && (rem = 1));
}
inline void advance(int& age, int thr) {
    (void)(age >= 0 && age < thr && (age = thr));
}
inline int& counter(uint8_t* b, size_t off) {
    return *reinterpret_cast<int*>(b + off);
}
inline void plan(uint8_t* ui) {
    auto &age = counter(ui, L::plan_age), &st = counter(ui, L::plan_step);
    (st == 5 && ui[L::checked_in] == 1)            ? advance(age, age <= 20 ? 20 : 301)
    : st == 8                                      ? advance(age, 61)
    : ((st == 15 || st == 17) && ui[L::paid] == 1) ? advance(age, 181)
    : st == 18                                     ? advance(age, 31)
                                                   : void();
}
template <class Resolve> void update(uint8_t* owner, const target::Profile& p, Resolve resolve) {
    const int ph = counter(owner, L::phase);
    if (ph == 7 || ph == 10 || ph == 19)
        return advance(counter(owner, ph == 7    ? L::session_intro
                                      : ph == 10 ? L::session_board
                                                 : L::caution_age),
                       ph == 7    ? 60
                       : ph == 10 ? 16
                                  : 240);
    if (ph != 5)
        return;
    const int cnt = counter(owner, L::players);
    for (int i = 0; cnt >= 1 && cnt <= 2 && i < cnt; ++i) {
        auto* pl = owner + i * L::player_stride;
        auto val = [&](uintptr_t va) -> int& { return *static_cast<int*>(resolve(va)); };
        const auto d = pl[L::dispatcher];
        if (d == 3) {
            const auto st = p.card_check_step + i * L::card_stride;
            (void)((val(st) == 9 || val(st) == 10) && (finish(val(st - 4), val(st) == 9 ? 180 : 4800), 1));
        } else if (d == 7) {
            const auto st = p.registration_step + i * L::registration_stride;
            (void)(val(st) == 8 && (finish(val(st - 4), 180), 1));
        } else if (d == 8) {
            const auto st = p.pin_step + i * L::pin_stride;
            (void)((val(st) == 10 || val(st) == 14) && (finish(val(st - 4), 220), 1));
        } else if (d == 9) {
            const auto st = p.board_step + i * L::board_stride;
            (void)(val(st) == 12 && (finish(val(st + L::board_time), 600), 1));
        } else if (d == 10)
            finish(val(p.entry_confirm_ticks + i * 4), 2400);
        else if (d == 14) {
            const uintptr_t st = p.entry_step_p1 + i * L::payment_stride;
            const int s = val(st);
            (s == 2 || s == 11 || s == 17 || s == 22)    ? finish(val(st + L::payment_time), 1200)
            : s == 16                                    ? advance(val(st + L::free_age), 480)
            : s == 18                                    ? plan(pl + L::plan)
            : (s == 27 && val(p.login_notice_step) == 5) ? advance(val(p.login_notice_step + 4), 900)
                                                         : void();
        }
    }
}
} // namespace gd::navigation::fast_login
