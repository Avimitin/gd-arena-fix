#pragma once
#include "routing_input.h"
#include <algorithm>

namespace gd::navigation {
enum class Screen {
    Hidden,
    Start,
    Guest,
    Style,
    Tutorial,
    Lane,
    Songs,
    Card,
    Plan,
    Board,
    Status,
    EntryChoice,
    Settings,
    Volume,
    Playing
};
struct Prompt {
    Screen screen = Screen::Hidden;
    int page = 0;
    bool operator==(const Prompt&) const = default;
};
enum class Instrument : int { Drums = 0, Guitar = 1, None = -1 };
struct CabinetInput {
    Instrument instrument = Instrument::None;
    unsigned held = 0, presses = 0;
    static constexpr unsigned red = 1, green = 2, blue = 4, yellow = 8, pink = 16, pick_up = 0x20, pick_down = 0x40,
                              pick = 0x80, snare = 0x02, high_tom = 0x04, low_tom = 0x08, right_cymbal = 0x10,
                              bass_pedal = 0x20, left_cymbal = 0x40, floor_tom = 0x100;
    unsigned drum_actions(Screen s) const {
        return (s == Screen::Hidden || s == Screen::Songs || s == Screen::Status || s == Screen::Playing)
                   ? 0
                   : (presses & high_tom ? Up : 0u) | (presses & low_tom ? Down : 0u) | (presses & snare ? Left : 0u) |
                         (presses & floor_tom ? Right : 0u) | (presses & left_cymbal ? Back : 0u) |
                         (presses & right_cymbal ? Accept : 0u);
    }
    unsigned actions(Screen s) const {
        if (instrument == Instrument::Drums || instrument != Instrument::Guitar)
            return instrument == Instrument::Drums ? drum_actions(s) : 0;
        if (s == Screen::Settings)
            return (held & blue ? PreviousTab : 0u) | (held & yellow ? NextTab : 0u);
        const bool entry = s == Screen::Start || s == Screen::Guest || s == Screen::EntryChoice || s == Screen::Card ||
                           s == Screen::Board || s == Screen::Plan,
                   sel = s == Screen::Style || s == Screen::Lane || s == Screen::Tutorial;
        return (!entry && !sel)
                   ? 0
                   : (held & red ? Up : 0u) | (held & green ? Down : 0u) |
                         ((entry ? (held & pink) != 0 : ((held & pink) && (presses & pick))) ? Accept : 0u) |
                         (!(held & pink) ? ((presses & pick_up ? Left : 0u) | (presses & pick_down ? Right : 0u)) : 0u);
    }
};

struct PanelFocus {
    bool drawn = false;
    POINT cursor{};
    double repeat_at = 0;
    template <size_t N> static LONG adjacent(const LONG (&vals)[N], LONG val, int dir) {
        for (size_t i = N; dir < 0 && i > 0; --i)
            if (vals[i - 1] < val)
                return vals[i - 1];
        for (size_t i = 0; dir > 0 && i < N; ++i)
            if (vals[i] > val)
                return vals[i];
        return val;
    }
    void move(Prompt prompt, unsigned keys, unsigned edge, double now) {
        constexpr unsigned arrows = Left | Right | Up | Down;
        if (!(keys & arrows) || (!(edge & arrows) && now < repeat_at))
            return;
        const int dx = !!(keys & Right) - !!(keys & Left), dy = !!(keys & Down) - !!(keys & Up), st = prompt.page;
        if (prompt.screen == Screen::Volume)
            cursor.x = dx < 0   ? 56
                       : dx > 0 ? 480
                                : cursor.x,
            cursor.y = dy < 0   ? 943
                       : dy > 0 ? 1110
                                : cursor.y,
            repeat_at = now + .22;
        else if (prompt.screen == Screen::Settings) {
            constexpr LONG rows[]{590, 667, 733, 802, 864, 927, 985, 1115, 1225},
                cols[]{80, 220, 336, 400, 464, 566, 720}, tabs[]{34, 118, 218, 340, 400, 458, 565, 675, 765},
                footer[]{45, 243, 617};
            cursor.y = adjacent(rows, cursor.y, dy);
            cursor.x = cursor.y == 1225   ? adjacent(footer, cursor.x, dx)
                       : cursor.y == 1115 ? adjacent(tabs, cursor.x, dx)
                                          : adjacent(cols, cursor.x, dx);
            repeat_at = now + (edge & arrows ? .32 : .13);
        } else if (prompt.screen == Screen::Plan) {
            constexpr LONG plans[]{315, 465, 615, 765, 915, 1075};
            cursor.y = adjacent(plans, cursor.y, dy), repeat_at = now + 0.3;
        } else if (prompt.screen == Screen::Card) {
            (void)(st == 5 && (cursor.x = dx < 0 ? 235 : dx > 0 ? 565 : cursor.x));
            if (st == 6 || st == 8) {
                constexpr LONG cols[]{282, 397, 513}, rows[]{577, 692, 808, 923, 1095}, lcols[]{439, 555, 670},
                    lrows[]{403, 519, 635, 752, 1110};
                cursor.x = st == 6 ? adjacent(cols, cursor.x, dx) : adjacent(lcols, cursor.x, dx);
                cursor.y = st == 6 ? adjacent(rows, cursor.y, dy) : adjacent(lrows, cursor.y, dy);
                cursor.x = cursor.y > 1000 ? 400 : (cursor.x == 400 ? (st == 6 ? 397 : 439) : cursor.x);
            }
            repeat_at = now + 0.24;
        } else
            cursor.x = std::clamp(cursor.x + dx * 35, 16L, 783L), cursor.y = std::clamp(cursor.y + dy * 35, 16L, 1263L),
            repeat_at = now + (edge & arrows ? 0.22 : 0.032);
    }
};

struct Navigator {
    Prompt prompt{};
    unsigned previous = 0, blocked_frets = 0;
    int choice = 0;
    POINT point{};
    bool pressed = false, guitar_plan = false, exiting = false;
    double release_at = 0, drum_plan_until = 0, began = 0, progress = 0;
    PanelFocus popup;
    enum class Hold { None, Exit, Plan, Retry, End } hold = Hold::None;

    routing::InputUpdate tap(POINT tgt, double now) {
        return point = tgt, pressed = true, release_at = now + .08,
               routing::InputUpdate{routing::InputEvent::Down, point};
    }
    routing::InputUpdate step(Prompt next, unsigned keys, bool focused, double now, bool premium = false,
                              bool volume = false, CabinetInput input = {}) {
        const bool changed = prompt != next;
        if (input.instrument == Instrument::Guitar) {
            (void)((!focused || changed) && (blocked_frets = input.held & (CabinetInput::red | CabinetInput::green |
                                                                           CabinetInput::blue | CabinetInput::yellow)));
            blocked_frets &= input.held, input.held &= ~blocked_frets;
        }
        (void)((!focused || changed) && !(input.presses = 0));
        const unsigned act = input.actions(next.screen);
        const bool drums = input.instrument == Instrument::Drums,
                   g_acc = input.instrument == Instrument::Guitar && (act & Accept) != 0,
                   cym_only = drums && input.presses == CabinetInput::right_cymbal && !keys,
                   k_acc = (keys & Accept) != 0;
        keys |= act;
        const unsigned edge = focused && !changed ? keys & ~previous : 0;
        previous = keys;
        if (changed) {
            popup = {}, prompt = next, choice = next.screen == Screen::Style ? 1 : 0;
            popup.cursor = next.screen == Screen::Guest         ? POINT{400, 1095}
                           : next.screen == Screen::EntryChoice ? (next.page == 11 ? POINT{400, 1095} : POINT{400, 640})
                           : next.screen == Screen::Settings    ? POINT{220, 590}
                           : next.screen == Screen::Volume      ? POINT{56, 943}
                           : next.screen == Screen::Plan        ? POINT{400, 1075}
                           : next.screen != Screen::Card        ? POINT{}
                           : next.page == 5                     ? POINT{565, 1095}
                           : next.page == 6                     ? POINT{282, 577}
                           : next.page == 8                     ? POINT{439, 403}
                                                                : POINT{400, 1095};
        }
        const bool wants_exit = focused && !changed && premium && next.screen == Screen::Songs && keys == ExitChord,
                   plan = focused && !changed && next.screen == Screen::Plan && popup.drawn,
                   wants_plan = plan && keys == Accept && (k_acc || g_acc) &&
                                (hold != Hold::Plan || (guitar_plan ? g_acc : k_acc));
        (void)((!plan || !drums || now > drum_plan_until || (!cym_only && (keys || input.presses))) &&
               !(drum_plan_until = 0));
        if (exiting)
            return (!wants_exit || now >= release_at)
                       ? (exiting = pressed = false, progress = 0, routing::InputUpdate{routing::InputEvent::Up, point})
                       : routing::InputUpdate{routing::InputEvent::Move, point};
        if (pressed)
            return (changed || !focused || now >= release_at)
                       ? (pressed = false, routing::InputUpdate{routing::InputEvent::Up, point})
                       : routing::InputUpdate{};
        const bool playing = focused && !changed && next.screen == Screen::Playing,
                   retry = playing && next.page == 2 && keys == Restart, end = playing && keys == EndSong;
        ((retry && edge == Restart) || (end && edge == EndSong))
            ? (void)(hold = retry ? Hold::Retry : Hold::End, began = now)
        : (wants_exit && edge == ExitChord) ? (void)(hold = Hold::Exit, began = now)
        : (wants_plan && edge == Accept)    ? (void)(hold = Hold::Plan, guitar_plan = g_acc, began = now)
                                            : void();
        if (hold != Hold::None) {
            const bool quit = hold == Hold::Exit;
            if (!(quit ? wants_exit : hold == Hold::Retry ? retry : hold == Hold::End ? end : wants_plan))
                return hold = Hold::None, progress = 0, routing::InputUpdate{};
            if ((progress = std::min(1.0, (now - began) / (quit ? 0.65 : 1.25))) < 1)
                return {};
            hold = Hold::None, progress = 0;
            return (retry || end) ? tap({retry       ? 600
                                         : next.page ? 200
                                                     : 400,
                                         165},
                                        now)
                                  : (exiting = quit, point = quit ? POINT{559, 44} : popup.cursor, pressed = true,
                                     release_at = now + (quit ? 2.0 : 0.08),
                                     routing::InputUpdate{routing::InputEvent::Down, point});
        }
        if (next.screen == Screen::Volume || next.screen == Screen::Settings || next.screen == Screen::EntryChoice) {
            if (!focused || !popup.drawn || changed)
                return {};
            if (next.screen == Screen::Volume && (edge == VolumeKey || edge == Back))
                return tap({45, 1230}, now);
            if (next.screen == Screen::Settings) {
                if (edge == Back)
                    return tap({617, 1225}, now);
                if ((keys & (PreviousTab | NextTab)) == PreviousTab && edge == PreviousTab)
                    return tap({34, 1115}, now);
                if ((keys & (PreviousTab | NextTab)) == NextTab && edge == NextTab)
                    return tap({765, 1115}, now);
            }
            return popup.move(next, keys, edge, now), (edge == Accept && !(keys & (Left | Right | Down | Up)))
                                                          ? tap(popup.cursor, now)
                                                          : routing::InputUpdate{};
        }
        if (volume && edge == VolumeKey &&
            (next.screen == Screen::Start || next.screen == Screen::Guest || next.screen == Screen::Songs))
            return tap({45, 1230}, now);
        if (next.screen == Screen::Guest) {
            (void)(edge == Down && (popup.cursor.y = 1230)),
                (void)((edge == Up || edge == Back) && (popup.cursor = {400, 1095}, 1));
            if (popup.cursor.y == 1230) {
                constexpr LONG langs[]{250, 400, 550};
                popup.cursor.x = PanelFocus::adjacent(langs, popup.cursor.x, !!(edge & Right) - !!(edge & Left));
                return (edge == Accept && popup.drawn) ? tap(popup.cursor, now) : routing::InputUpdate{};
            }
        }
        (void)(plan && drums && act == Back && (popup.cursor = {400, 1075}, 1));
        if (next.screen == Screen::Plan && edge == Accept)
            return (plan && cym_only) ? (drum_plan_until > 0 ? (drum_plan_until = 0, tap(popup.cursor, now))
                                                             : (drum_plan_until = now + .6, routing::InputUpdate{}))
                                      : routing::InputUpdate{};
        if (next.screen == Screen::Card || next.screen == Screen::Plan)
            return (!popup.drawn || !focused)
                       ? routing::InputUpdate{}
                       : (popup.move(next, keys, edge, now),
                          (next.screen != Screen::Plan && edge == Accept && !(keys & (Left | Right | Down | Up)))
                              ? tap(popup.cursor, now)
                              : routing::InputUpdate{});
        if (!edge || next.screen == Screen::Hidden || next.screen == Screen::Songs)
            return {};
        const int count = next.screen == Screen::Style ? 2 : next.screen == Screen::Lane ? 3 : 1;
        if (edge & (Left | Right))
            return (void)((edge & (Left | Right)) != (Left | Right) &&
                          (choice = (choice + (edge & Right ? 1 : count - 1)) % count, 1)),
                   routing::InputUpdate{};
        if (edge == Back && next.screen == Screen::Tutorial && next.page > 0)
            return tap({400, 910}, now);
        return edge != Accept                                                      ? routing::InputUpdate{}
               : (next.screen == Screen::Start || next.screen == Screen::Tutorial) ? tap({400, 620}, now)
               : next.screen == Screen::Board                                      ? tap({400, 650}, now)
               : next.screen == Screen::Guest                                      ? tap({400, 1095}, now)
               : next.screen == Screen::Style ? tap({400, choice == 0 ? 460 : 860}, now)
               : next.screen == Screen::Lane  ? tap({400, 440 + choice * 290}, now)
                                              : routing::InputUpdate{};
    }
};

struct Numpad {
    struct Press {
        unsigned digit;
        bool released;
    } pending[10]{};
    unsigned down = 0, count = 0;
    int page = 0;
    void consume(unsigned idx) {
        std::move(pending + idx + 1, pending + count, pending + idx), pending[--count] = {};
    }
    int poll(int panel, unsigned held, int native) {
        constexpr int scan[]{0, 1, 5, 9, 2, 6, 10, 3, 7, 11};
        if (page != panel || !panel)
            return *this = {}, page = panel, down = held, native;
        for (unsigned i = 0; i < count; ++i)
            pending[i].released |= !(held & (1u << pending[i].digit));
        for (unsigned i = 0; i < 10 && count < 10; ++i)
            (void)(((held & ~down) & (1u << i)) && (pending[count++] = {i, false}, 1));
        down = held;
        for (unsigned i = 0; native >= 0 && i < count; ++i)
            if (scan[pending[i].digit] == native)
                return consume(i), native;
        if (native >= 0 || !count || !pending[0].released)
            return native;
        const int code = scan[pending[0].digit];
        return consume(0), code;
    }
};
ExtraHook keypad_hook();
void update_login();
void update();
void draw(IDirect3DDevice9* device, IDirect3DSurface9* destination);
void reset();
} // namespace gd::navigation
