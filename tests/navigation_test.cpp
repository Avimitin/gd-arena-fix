#include "../src/navigation.h"
#include "../src/fast_login.h"
#include <map>
#include "../src/config.h"
#include <cstdio>
using namespace gd::navigation;
using gd::routing::InputEvent;
#define CHECK(x)                                                                                                       \
    do {                                                                                                               \
        if (!(x)) {                                                                                                    \
            std::printf("failed line %d\n", __LINE__);                                                                 \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (false)

int main() {
    {
        using G = GuitarInput;
        // Native masks observed using the named P1 inputs. Test the actual
        // bit patterns so exchanging the two constants cannot silently pass.
        const G up{0x20, 0xa0}, down{0x40, 0xc0}, pink_up{0x30, 0xa0}, pink_down{0x50, 0xc0};
        CHECK(up.actions(Screen::Card) == Left && down.actions(Screen::Card) == Right);
        CHECK(pink_up.actions(Screen::Card) == Accept && pink_down.actions(Screen::Card) == Accept);
        const G purple{0x10, 0};
        Navigator nav;
        auto play = [&](Prompt prompt, unsigned held, unsigned pressed, double time, bool focus = true,
                        unsigned keyboard = 0) {
            return nav.step(prompt, keyboard, focus, time, false, false, {held, pressed}).event;
        };
        for (auto screen : {Screen::Songs, Screen::Playing, Screen::Hidden, Screen::Status, Screen::Volume}) {
            const G all{0xff, 0xff};
            CHECK(all.actions(screen) == 0);
            CHECK(purple.actions(screen) == 0);
        }
        const G blue{G::blue, 0};
        CHECK(blue.actions(Screen::Card) == 0 && blue.actions(Screen::Settings) == PreviousTab);
        CHECK(purple.actions(Screen::Settings) == 0);
        for (auto screen : {Screen::Style, Screen::Lane, Screen::Tutorial}) {
            CHECK(purple.actions(screen) == 0);
            CHECK(pink_up.actions(screen) == Accept && pink_down.actions(screen) == Accept);
        }
        for (auto screen : {Screen::Start, Screen::Guest, Screen::Board, Screen::EntryChoice}) {
            Prompt entry{screen};
            CHECK(play(entry, G::pink, 0, 0) == InputEvent::None);
            nav.popup.drawn = true;
            CHECK(play(entry, G::pink, 0, .1) == InputEvent::None);
            CHECK(play(entry, 0, 0, .15) == InputEvent::None);
            CHECK(play(entry, G::pink, 0, .2) == InputEvent::Down);
            CHECK(play(entry, G::pink, 0, .3) == InputEvent::Up);
        }
        for (int page : {6, 8}) {
            Prompt pin{Screen::Card, page};
            play(pin, 0, 0, 1);
            nav.popup.drawn = true;
            const auto first = nav.popup.cursor;
            play(pin, G::green, 0, 1.1);
            CHECK(nav.popup.cursor.y > first.y);
            play(pin, G::red, 0, 1.2);
            CHECK(nav.popup.cursor.y == first.y);
            play(pin, 0, G::pick | G::pick_down, 1.3);
            CHECK(nav.popup.cursor.x > first.x);
            play(pin, 0, G::pick | G::pick_up, 1.4);
            CHECK(nav.popup.cursor.x == first.x);
            CHECK(play(pin, G::pink, 0, 2) == InputEvent::Down);
            CHECK(nav.point.x == first.x && nav.point.y == first.y);
            CHECK(play(pin, G::pink, 0, 2.1) == InputEvent::Up);
            CHECK(play(pin, G::pink, G::pick | G::pick_down, 2.2) == InputEvent::None);
            CHECK(nav.popup.cursor.x == first.x);
            CHECK(play(pin, 0, 0, 2.3) == InputEvent::None);
            CHECK(play(pin, G::pink, 0, 2.4) == InputEvent::Down);
            CHECK(play(pin, G::pink, 0, 2.5, false) == InputEvent::Up);
            CHECK(play(pin, G::pink, 0, 2.6) == InputEvent::None);
        }
        Prompt plan{Screen::Plan};
        play(plan, G::pink, 0, 3);
        nav.popup.drawn = true;
        CHECK(play(plan, G::pink, 0, 5) == InputEvent::None && nav.hold == Navigator::Hold::None);
        play(plan, G::red, 0, 5.1);
        CHECK(nav.popup.cursor.y == 915);
        play(plan, G::pink, 0, 5.2);
        CHECK(play(plan, G::pink, 0, 6.2) == InputEvent::None && nav.progress > 0);
        CHECK(play(plan, 0, 0, 6.3, true, Accept) == InputEvent::None && nav.hold == Navigator::Hold::None);
        play(plan, 0, 0, 6.4);
        play(plan, G::pink, 0, 7);
        CHECK(play(plan, G::pink, 0, 8.3, false) == InputEvent::None && nav.hold == Navigator::Hold::None);
        play(plan, 0, 0, 8.4);
        play(plan, G::pink, 0, 9);
        CHECK(play(plan, G::pink, 0, 10.24) == InputEvent::None);
        CHECK(play(plan, G::pink, 0, 10.25) == InputEvent::Down && nav.point.y == 915);
        CHECK(play(plan, G::pink, 0, 10.35) == InputEvent::Up);
        CHECK(play(plan, G::pink, 0, 12) == InputEvent::None);
    }
    Navigator n;
    auto key = [&](Screen screen, unsigned keys, double time, bool focus = true, int page = 0) {
        return n.step({screen, page}, keys, focus, time).event;
    };
    CHECK(key(Screen::Hidden, Accept, 0) == InputEvent::None);
    CHECK(key(Screen::Start, Accept, 1) == InputEvent::None);
    key(Screen::Start, 0, 2);
    CHECK(key(Screen::Start, Accept, 3) == InputEvent::Down && n.point.y == 620);
    CHECK(key(Screen::Guest, Accept, 3.01) == InputEvent::Up && n.point.y == 620);
    CHECK(key(Screen::Guest, Accept, 4) == InputEvent::None);
    key(Screen::Guest, 0, 5);
    CHECK(key(Screen::Guest, Accept, 6) == InputEvent::Down && n.point.y == 1095);
    CHECK(key(Screen::Guest, 0, 6.01, false) == InputEvent::Up);
    key(Screen::Style, 0, 7);
    CHECK(n.choice == 1);
    key(Screen::Style, Left, 8);
    CHECK(n.choice == 0);
    CHECK(key(Screen::Style, Accept, 9) == InputEvent::Down && n.point.y == 460);
    CHECK(key(Screen::Style, Accept, 9.04) == InputEvent::None);
    CHECK(key(Screen::Style, Accept, 9.1) == InputEvent::Up);
    key(Screen::Tutorial, 0, 10);
    CHECK(key(Screen::Tutorial, Back, 11) == InputEvent::None);
    key(Screen::Tutorial, 0, 12, true, 1);
    CHECK(key(Screen::Tutorial, Back, 13, true, 1) == InputEvent::Down && n.point.y == 910);
    CHECK(key(Screen::Lane, 0, 14) == InputEvent::Up);
    key(Screen::Lane, Left, 15);
    CHECK(n.choice == 2);
    key(Screen::Lane, Right, 16);
    CHECK(n.choice == 0);
    CHECK(key(Screen::Hidden, Accept, 17) == InputEvent::None);
    key(Screen::Songs, 0, 18, true, 1);
    CHECK(key(Screen::Songs, Accept, 19, true, 1) == InputEvent::None);
    CHECK(key(Screen::Songs, Right, 20, true, 1) == InputEvent::None);
    CHECK(key(Screen::Songs, Accept, 21, true, 1) == InputEvent::None);
    CHECK(key(Screen::Songs, NextTab, 22, true, 1) == InputEvent::None);
    CHECK(parse_binding(L"s+h").second == 'H');
    CHECK(parse_binding(L"F12").first == VK_F12);
    CHECK(parse_binding(L"shift+PageUp").second == VK_PRIOR);
    CHECK(!parse_binding(L"H+H").first && !parse_binding(L"off").first && !parse_binding(L"A+B+C").first);
    CHECK(parse_binding(L"S+H").conflicts(parse_binding(L"H+S")));
    CHECK(parse_binding(L"S+H").conflicts(parse_binding(L"H")));
    CHECK(!parse_binding(L"S+H").conflicts(parse_binding(L"S+G")));
    Prompt song{Screen::Songs, 1};
    n.step(song, 0, true, 30);
    CHECK(n.step(song, ExitChord, true, 31, false).event == InputEvent::None);
    CHECK(n.step(song, ExitChord, true, 32, true).event == InputEvent::None);
    n.step(song, 0, true, 33);
    n.step(song, ExitChord, true, 34, true);
    CHECK(n.step(song, 0, true, 34.5, true).event == InputEvent::None && !n.pressed);
    n.step(song, ExitChord, true, 35, true);
    CHECK(n.step(song, ExitChord, true, 35.7, true).event == InputEvent::Down);
    CHECK(n.step(song, ExitChord, true, 35.8, true).event == InputEvent::Move);
    CHECK(n.step(song, ExitChord, true, 35.9, false).event == InputEvent::Up);
    Prompt plan{Screen::Plan};
    n.step(plan, 0, true, 36);
    n.popup.drawn = true;
    CHECK(n.popup.cursor.y == 1075);
    n.step(plan, Accept, true, 37);
    CHECK(n.step(plan, 0, true, 38).event == InputEvent::None && !n.pressed);
    n.step(plan, Accept, true, 39);
    CHECK(n.step(plan, Accept, true, 40.3).event == InputEvent::Down);
    CHECK(n.step(plan, Accept, true, 40.4).event == InputEvent::Up);
    CHECK(n.step(plan, Accept, true, 42).event == InputEvent::None);
    n.step(song, 0, true, 43);
    CHECK(key(Screen::Settings, 0, 45) == InputEvent::None);
    CHECK(key(Screen::Settings, Accept, 46) == InputEvent::None);
    n.popup.drawn = true;
    key(Screen::Settings, Left, 47);
    CHECK(key(Screen::Settings, Accept, 48) == InputEvent::Down && n.point.x == 80);
    key(Screen::Settings, 0, 49);
    CHECK(key(Screen::Settings, Back, 50) == InputEvent::Down && n.point.x == 617);
    n.step(song, 0, true, 51);
    CHECK(n.step(song, VolumeKey, true, 52).event == InputEvent::None);
    n.step(song, 0, true, 53);
    CHECK(n.step(song, VolumeKey, true, 54, false, true).event == InputEvent::Down);
    key(Screen::Volume, 0, 55);
    n.popup.drawn = true;
    key(Screen::Volume, Right, 56);
    CHECK(key(Screen::Volume, Accept, 57) == InputEvent::Down && n.point.x == 480);
    key(Screen::Playing, 0, 58);
    key(Screen::Playing, Restart, 59);
    CHECK(key(Screen::Playing, Restart, 61) == InputEvent::None);
    key(Screen::Playing, EndSong, 62);
    CHECK(key(Screen::Playing, 0, 63) == InputEvent::None);
    key(Screen::Playing, EndSong, 64);
    CHECK(key(Screen::Playing, EndSong, 65.3) == InputEvent::Down && n.point.x == 400);
    key(Screen::Playing, 0, 66, true, 2);
    key(Screen::Playing, Restart, 67, true, 2);
    CHECK(key(Screen::Playing, Restart, 68.3, true, 2) == InputEvent::Down && n.point.x == 600);
    CHECK(key(Screen::Hidden, Restart, 68.31) == InputEvent::Up);
    key(Screen::Guest, 0, 69);
    n.popup.drawn = true;
    key(Screen::Guest, Down, 70);
    key(Screen::Guest, Left, 71);
    CHECK(key(Screen::Guest, Accept, 72) == InputEvent::Down && n.point.x == 250 && n.point.y == 1230);
    key(Screen::Guest, 0, 73);
    key(Screen::Guest, Up, 74);
    CHECK(key(Screen::Guest, Accept, 75) == InputEvent::Down && n.point.y == 1095);
    key(Screen::EntryChoice, 0, 76, true, 3);
    CHECK(key(Screen::EntryChoice, Accept, 77, true, 3) == InputEvent::None);
    n.popup.drawn = true;
    key(Screen::EntryChoice, Left, 78, true, 3);
    CHECK(key(Screen::EntryChoice, Accept, 79, true, 3) == InputEvent::Down && n.point.x == 365);
    key(Screen::Settings, 0, 80);
    n.popup.drawn = true;
    CHECK(key(Screen::Settings, NextTab, 81) == InputEvent::Down && n.point.x == 765 && n.point.y == 1115);
    CHECK(key(Screen::Settings, NextTab, 82) == InputEvent::Up);
    CHECK(key(Screen::Settings, NextTab, 83) == InputEvent::None);
    key(Screen::Settings, 0, 84);
    CHECK(key(Screen::Settings, NextTab | PreviousTab, 85) == InputEvent::None);
    key(Screen::Settings, 0, 86);
    CHECK(key(Screen::Settings, PreviousTab, 87) == InputEvent::Down && n.point.x == 34);
    CHECK(key(Screen::Hidden, 0, 88) == InputEvent::Up);
    CHECK(key(Screen::Hidden, Accept, 89) == InputEvent::None);
    Numpad pad;
    CHECK(pad.poll(6, 1, -1) == -1 && pad.poll(6, 0, -1) == -1);
    constexpr int codes[]{0, 1, 5, 9, 2, 6, 10, 3, 7, 11};
    for (unsigned i = 0; i < 10; ++i) {
        CHECK(pad.poll(6, 1u << i, -1) == -1);
        CHECK(pad.poll(6, 0, -1) == codes[i]);
        CHECK(pad.poll(6, 1u << i, codes[i]) == codes[i]);
        CHECK(pad.poll(6, 0, -1) == -1);
    }
    CHECK(pad.poll(6, 4, -1) == -1 && pad.poll(8, 0, -1) == -1);
    CHECK(pad.poll(8, 4, -1) == -1 && pad.poll(8, 0, -1) == 5);
    CHECK(pad.poll(0, 4, -1) == -1 && pad.poll(0, 0, -1) == -1);
    for (int page : {6, 8}) {
        CHECK(pad.poll(page, 0, -1) == -1);
        // Press 9 then 2, release 2 first and press it again before 9 is up.
        CHECK(pad.poll(page, 512, -1) == -1 && pad.poll(page, 516, -1) == -1);
        CHECK(pad.poll(page, 512, -1) == -1 && pad.poll(page, 516, -1) == -1);
        CHECK(pad.poll(page, 0, -1) == codes[9]);
        CHECK(pad.poll(page, 0, -1) == codes[2]);
        CHECK(pad.poll(page, 0, -1) == codes[2]);
        CHECK(pad.poll(page, 0, -1) == -1);
        // A cabinet event for the first press must not drop the next one.
        CHECK(pad.poll(page, 512, -1) == -1 && pad.poll(page, 516, codes[9]) == codes[9]);
        CHECK(pad.poll(page, 0, -1) == codes[2] && pad.poll(page, 0, -1) == -1);
    }
    {
        namespace l = gd::target::layout::login;
        const auto& p = gd::target::delta;
        std::vector<uint8_t> owner(gd::target::layout::entry_fixture_size);
        std::map<uintptr_t, int> fields;
        auto run = [&] {
            fast_login::update(owner.data(), p, [&](uintptr_t va) -> void* { return &fields.at(va); });
        };
        auto& phase = fast_login::counter(owner.data(), l::phase);
        auto& age = fast_login::counter(owner.data(), l::caution_age);
        for (int wait : {13, 16, 18, 20}) {
            phase = wait;
            run();
            CHECK(age == 0);
        }
        phase = 19;
        run();
        CHECK(age == 240);
        age = -1;
        run();
        CHECK(age == -1);
        phase = 5;
        auto& count = fast_login::counter(owner.data(), l::players);
        count = 1;
        auto& dispatcher = owner[l::dispatcher];
        auto check = [&](int machine, uintptr_t state, int step, uintptr_t timer, int initial, int expected) {
            dispatcher = static_cast<uint8_t>(machine);
            fields.clear();
            fields[state] = step;
            fields[timer] = initial;
            run();
            return fields.at(timer) == expected && fields.at(state) == step;
        };
        CHECK(check(3, p.card_check_step, 9, p.card_check_step - 4, 120, 1));
        CHECK(check(3, p.card_check_step, 10, p.card_check_step - 4, 4800, 1));
        CHECK(check(3, p.card_check_step, 12, p.card_check_step - 4, 1230, 1230)); // agreement
        CHECK(check(7, p.registration_step, 8, p.registration_step - 4, 180, 1));
        CHECK(check(7, p.registration_step, 5, p.registration_step - 4, 300, 300)); // invalid PIN
        CHECK(check(8, p.pin_step, 14, p.pin_step - 4, 220, 1));
        CHECK(check(8, p.pin_step, 9, p.pin_step - 4, 240, 240));
        CHECK(check(9, p.board_step, 12, p.board_step + l::board_time, 600, 1));
        CHECK(check(9, p.board_step, 13, p.board_step + l::board_time, 240, 240));
        const auto step = p.entry_step_p1;
        for (int s : {2, 11, 17, 22})
            CHECK(check(14, step, s, step + l::payment_time, 20, 1));
        for (int s : {1, 14, 20, 21, 23, 24, 25})
            CHECK(check(14, step, s, step + l::payment_time, 40, 40));
        CHECK(check(14, step, 16, step + l::free_age, 0, 480));
        fields[step] = 27;
        fields[p.login_notice_step] = 5;
        fields[p.login_notice_step + 4] = 1;
        run();
        CHECK(fields.at(p.login_notice_step + 4) == 900);
        fields[step] = 18;
        auto ui = owner.data() + l::plan;
        auto& substep = fast_login::counter(ui, l::plan_step);
        auto& ticks = fast_login::counter(ui, l::plan_age);
        substep = 5;
        run();
        CHECK(ticks == 0); // no check-in success
        ui[l::checked_in] = 1;
        run();
        CHECK(ticks == 20);
        ++ticks;
        run();
        CHECK(ticks == 301);
        substep = 8;
        ticks = 0;
        run();
        CHECK(ticks == 61 && substep == 8);
        ticks = 0;
        for (int s : {3, 9, 11, 12, 13, 15, 17}) {
            substep = s;
            run();
            CHECK(ticks == 0);
        }
        ui[l::paid] = 1;
        run();
        CHECK(ticks == 181);
        fields.clear();
        dispatcher = 10;
        count = 2;
        fields[p.entry_confirm_ticks] = 2400;
        owner[l::dispatcher + l::player_stride] = 8;
        fields[p.pin_step + l::pin_stride] = 10;
        fields[p.pin_step + l::pin_stride - 4] = 220;
        run();
        CHECK(fields.at(p.entry_confirm_ticks) == 1 && fields.at(p.pin_step + l::pin_stride - 4) == 1);
    }
    KeyMap map;
    for (size_t i = 0; i < std::size(bindings); ++i) {
        map.values[i] = parse_binding(bindings[i].fallback);
        CHECK(map.values[i].label() == bindings[i].fallback);
    }
    CHECK(map.sample([](int vk) { return vk == 'R'; }) == 0);
    CHECK(map.sample([](int vk) { return vk == 'R' || vk == 'T'; }) == Restart);
    return 0;
}
