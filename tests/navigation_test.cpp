#include "../src/navigation.h"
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
    int age = 1;
    shorten_caution(18, age);
    shorten_caution(20, age);
    CHECK(age == 1);
    shorten_caution(19, age);
    CHECK(age == 240);
    age = -1;
    shorten_caution(19, age);
    CHECK(age == -1);
    KeyMap map;
    for (size_t i = 0; i < std::size(bindings); ++i) {
        map.values[i] = parse_binding(bindings[i].fallback);
        CHECK(map.values[i].label() == bindings[i].fallback);
    }
    CHECK(map.sample([](int vk) { return vk == 'R'; }) == 0);
    CHECK(map.sample([](int vk) { return vk == 'R' || vk == 'T'; }) == Restart);
    return 0;
}
