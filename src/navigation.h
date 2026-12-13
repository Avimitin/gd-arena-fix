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

// The same P1 sample holds different bits depending on VER_GAME.
enum class Instrument : int { Drums = 0, Guitar = 1, None = -1 };
struct CabinetInput {
    Instrument instrument = Instrument::None;
    unsigned held = 0, presses = 0;
    static constexpr unsigned red = 1, green = 2, blue = 4, yellow = 8, pink = 16;
    static constexpr unsigned pick_up = 0x20, pick_down = 0x40, pick = 0x80;
    static constexpr unsigned snare = 0x02, high_tom = 0x04, low_tom = 0x08, right_cymbal = 0x10, bass_pedal = 0x20,
                              left_cymbal = 0x40, floor_tom = 0x100;

    unsigned drum_actions(Screen screen) const {
        switch (screen) {
        case Screen::Start:
        case Screen::Guest:
        case Screen::EntryChoice:
        case Screen::Card:
        case Screen::Board:
        case Screen::Plan:
        case Screen::Style:
        case Screen::Lane:
        case Screen::Tutorial:
        case Screen::Settings:
        case Screen::Volume:
            break;
        default:
            // Song selection handles double bass pedal natively. Never
            // translate gameplay hits or inject a second settings tap.
            return 0;
        }
        return (presses & high_tom ? Up : 0u) | (presses & low_tom ? Down : 0u) | (presses & snare ? Left : 0u) |
               (presses & floor_tom ? Right : 0u) | (presses & left_cymbal ? Back : 0u) |
               (presses & right_cymbal ? Accept : 0u);
    }
    unsigned actions(Screen screen) const {
        if (instrument == Instrument::Drums)
            return drum_actions(screen);
        if (instrument != Instrument::Guitar)
            return 0;
        if (screen == Screen::Settings)
            return (held & blue ? PreviousTab : 0u) | (held & yellow ? NextTab : 0u);
        bool confirm = false;
        switch (screen) {
        case Screen::Start:
        case Screen::Guest:
        case Screen::EntryChoice:
        case Screen::Card:
        case Screen::Board:
        case Screen::Plan:
            confirm = (held & pink) != 0;
            break;
        case Screen::Style:
        case Screen::Lane:
        case Screen::Tutorial:
            // These belong to song selection. Keep the existing P + pick.
            confirm = (held & pink) && (presses & pick);
            break;
        default:
            return 0;
        }
        unsigned keys = (held & red ? Up : 0u) | (held & green ? Down : 0u);
        if (confirm)
            keys |= Accept;
        if (!(held & pink)) {
            if (presses & pick_up)
                keys |= Left;
            if (presses & pick_down)
                keys |= Right;
        }
        return keys;
    }
};

// Focus and repeat timer for the native SMALL panels.
struct PanelFocus {
    bool drawn = false;
    POINT cursor{};
    double repeat_at = 0;
    template <size_t N> static LONG adjacent(const LONG (&values)[N], LONG value, int direction) {
        if (direction < 0) {
            for (size_t i = N; i > 0; --i)
                if (values[i - 1] < value)
                    return values[i - 1];
        } else if (direction > 0) {
            for (auto v : values)
                if (v > value)
                    return v;
        }
        return value;
    }
    void move(Prompt prompt, unsigned keys, unsigned edge, double now) {
        const int state = prompt.page;
        constexpr unsigned arrows = Left | Right | Up | Down;
        if (!(keys & arrows) || (!(edge & arrows) && now < repeat_at))
            return;
        const int dx = !!(keys & Right) - !!(keys & Left), dy = !!(keys & Down) - !!(keys & Up);
        if (prompt.screen == Screen::Volume) {
            if (dx)
                cursor.x = dx < 0 ? 56 : 480;
            if (dy)
                cursor.y = dy < 0 ? 943 : 1110;
            repeat_at = now + .22;
            return;
        }
        if (prompt.screen == Screen::Settings) {
            // Shared positions on Basic, Detailed and song list settings pages.
            constexpr LONG rows[]{590, 667, 733, 802, 864, 927, 985, 1115, 1225};
            constexpr LONG cols[]{80, 220, 336, 400, 464, 566, 720};
            constexpr LONG tabs[]{34, 118, 218, 340, 400, 458, 565, 675, 765};
            constexpr LONG footer[]{45, 243, 617};
            cursor.y = adjacent(rows, cursor.y, dy);
            cursor.x = cursor.y == 1225   ? adjacent(footer, cursor.x, dx)
                       : cursor.y == 1115 ? adjacent(tabs, cursor.x, dx)
                                          : adjacent(cols, cursor.x, dx);
            repeat_at = now + (edge & arrows ? .32 : .13);
            return;
        }
        if (prompt.screen == Screen::Plan) {
            constexpr LONG plans[]{315, 465, 615, 765, 915, 1075};
            cursor.y = adjacent(plans, cursor.y, dy);
            repeat_at = now + 0.3;
            return;
        }
        if (prompt.screen == Screen::Card) {
            if (state == 5)
                cursor.x = dx < 0 ? 235 : dx > 0 ? 565 : cursor.x;
            if (state == 6 || state == 8) {
                // Follow the visible buttons. The game shuffles the digits on each new keypad.
                constexpr LONG cols[]{282, 397, 513}, rows[]{577, 692, 808, 923, 1095};
                constexpr LONG login_cols[]{439, 555, 670}, login_rows[]{403, 519, 635, 752, 1110};
                cursor.x = state == 6 ? adjacent(cols, cursor.x, dx) : adjacent(login_cols, cursor.x, dx);
                cursor.y = state == 6 ? adjacent(rows, cursor.y, dy) : adjacent(login_rows, cursor.y, dy);
                if (cursor.y > 1000)
                    cursor.x = 400;
                else if (state == 6 && cursor.x == 400)
                    cursor.x = 397;
                else if (state == 8 && cursor.x == 400)
                    cursor.x = 439;
            }
            repeat_at = now + 0.24;
            return;
        }
        // Registration and the first-play notice have variable layouts.
        cursor.x = std::clamp(cursor.x + dx * 35, 16L, 783L);
        cursor.y = std::clamp(cursor.y + dy * 35, 16L, 1263L);
        repeat_at = now + (edge & arrows ? 0.22 : 0.032);
    }
};

struct Navigator {
    Prompt prompt{};
    unsigned previous = 0;
    int choice = 0;
    POINT point{};
    bool pressed = false;
    double release_at = 0;
    PanelFocus popup;
    enum class Hold { None, Exit, Plan, Retry, End };
    Hold hold = Hold::None;
    bool guitar_plan = false;
    double drum_plan_until = 0;
    unsigned blocked_frets = 0;
    double began = 0;
    double progress = 0;
    bool exiting = false;

    routing::InputUpdate tap(POINT target, double now) {
        point = target;
        pressed = true;
        release_at = now + .08;
        return {routing::InputEvent::Down, point};
    }
    // The game samples one mouse state per frame. Keep each tap alive across
    // several samples, then release even if the scene or foreground changed.
    routing::InputUpdate step(Prompt next, unsigned keys, bool focused, double now, bool premium = false,
                              bool volume = false, CabinetInput input = {}) {
        const bool changed = prompt != next;
        if (input.instrument == Instrument::Guitar) {
            if (!focused || changed)
                blocked_frets =
                    input.held & (CabinetInput::red | CabinetInput::green | CabinetInput::blue | CabinetInput::yellow);
            blocked_frets &= input.held;
            input.held &= ~blocked_frets;
        }
        if (!focused || changed)
            input.presses = 0;
        const unsigned actions = input.actions(next.screen);
        const bool drums = input.instrument == Instrument::Drums;
        const bool guitar_accept = input.instrument == Instrument::Guitar && (actions & Accept) != 0;
        const bool cymbal_only = drums && input.presses == CabinetInput::right_cymbal && keys == 0;
        const bool keyboard_accept = (keys & Accept) != 0;
        keys |= actions;
        const unsigned edge = focused && !changed ? keys & ~previous : 0;
        previous = keys;
        if (changed) {
            popup = {};
            prompt = next;
            if (next.screen == Screen::Guest)
                popup.cursor = {400, 1095};
            if (next.screen == Screen::EntryChoice)
                popup.cursor = next.page == 11 ? POINT{400, 1095} : POINT{400, 640};
            if (next.screen == Screen::Settings)
                popup.cursor = {220, 590};
            if (next.screen == Screen::Volume)
                popup.cursor = {56, 943};
            choice = next.screen == Screen::Style ? 1 : 0;
            if (next.screen == Screen::Plan || next.screen == Screen::Card) {
                popup.cursor = {400, 1095};
                if (next.screen == Screen::Plan)
                    popup.cursor = {400, 1075};
                else if (next.page == 5)
                    popup.cursor = {565, 1095};
                else if (next.page == 6)
                    popup.cursor = {282, 577};
                else if (next.page == 8)
                    popup.cursor = {439, 403};
            }
        }
        const bool wants_exit = focused && !changed && premium && next.screen == Screen::Songs && keys == ExitChord;
        const bool plan = focused && !changed && next.screen == Screen::Plan && popup.drawn;
        const bool wants_plan = plan && keys == Accept && (keyboard_accept || guitar_accept) &&
                                (hold != Hold::Plan || (guitar_plan ? guitar_accept : keyboard_accept));
        if (!plan || !drums || now > drum_plan_until || (!cymbal_only && (keys || input.presses)))
            drum_plan_until = 0;
        if (exiting) {
            if (!wants_exit || now >= release_at) {
                exiting = false;
                pressed = false;
                progress = 0;
                return {routing::InputEvent::Up, point};
            }
            return {routing::InputEvent::Move, point};
        }
        if (pressed) {
            if (changed || !focused || now >= release_at) {
                pressed = false;
                return {routing::InputEvent::Up, point};
            }
            return {};
        }
        const bool playing = focused && !changed && next.screen == Screen::Playing;
        const bool retry = playing && next.page == 2 && keys == Restart;
        const bool end = playing && keys == EndSong;
        if ((retry && edge == Restart) || (end && edge == EndSong)) {
            hold = retry ? Hold::Retry : Hold::End;
            began = now;
        } else if (wants_exit && edge == ExitChord) {
            hold = Hold::Exit;
            began = now;
        } else if (wants_plan && edge == Accept) {
            hold = Hold::Plan;
            guitar_plan = guitar_accept;
            began = now;
        }
        if (hold != Hold::None) {
            const bool quit = hold == Hold::Exit;
            if (!(quit ? wants_exit : hold == Hold::Retry ? retry : hold == Hold::End ? end : wants_plan)) {
                hold = Hold::None;
                progress = 0;
                return {};
            }
            progress = std::min(1.0, (now - began) / (quit ? 0.65 : 1.25));
            if (progress < 1)
                return {};
            hold = Hold::None;
            progress = 0;
            if (retry || end)
                return tap({retry ? 600 : next.page ? 200 : 400, 165}, now);
            exiting = quit;
            point = quit ? POINT{559, 44} : popup.cursor;
            pressed = true;
            release_at = now + (quit ? 2.0 : 0.08);
            return {routing::InputEvent::Down, point};
        }
        if (next.screen == Screen::Volume || next.screen == Screen::Settings || next.screen == Screen::EntryChoice) {
            if (!focused || !popup.drawn || changed)
                return {};
            if (next.screen == Screen::Volume && (edge == VolumeKey || edge == Back))
                return tap({45, 1230}, now);
            if (next.screen == Screen::Settings) {
                if (edge == Back)
                    return tap({617, 1225}, now);
                // The game already handles red/green, pick and double pink.
                // A fresh blue or yellow fret taps the native page arrow.
                if ((keys & (PreviousTab | NextTab)) == PreviousTab && edge == PreviousTab)
                    return tap({34, 1115}, now);
                if ((keys & (PreviousTab | NextTab)) == NextTab && edge == NextTab)
                    return tap({765, 1115}, now);
            }
            popup.move(next, keys, edge, now);
            if (edge == Accept && !(keys & (Left | Right | Down | Up)))
                return tap(popup.cursor, now);
            return {};
        }
        if (volume && edge == VolumeKey &&
            (next.screen == Screen::Start || next.screen == Screen::Guest || next.screen == Screen::Songs))
            return tap({45, 1230}, now);
        if (next.screen == Screen::Guest) {
            if (edge == Down)
                popup.cursor.y = 1230;
            if (edge == Up || edge == Back)
                popup.cursor = {400, 1095};
            if (popup.cursor.y == 1230) {
                constexpr LONG languages[]{250, 400, 550};
                popup.cursor.x = PanelFocus::adjacent(languages, popup.cursor.x, !!(edge & Right) - !!(edge & Left));
                if (edge == Accept && popup.drawn)
                    return tap(popup.cursor, now);
                return {};
            }
        }
        // A pad only reports a strike. Require two distinct hits on the
        // same visible plan, without borrowing a keyboard or fret hold.
        if (plan && drums && actions == Back)
            popup.cursor = {400, 1075};
        if (next.screen == Screen::Plan && edge == Accept) {
            if (plan && cymbal_only) {
                if (drum_plan_until > 0) {
                    drum_plan_until = 0;
                    return tap(popup.cursor, now);
                }
                drum_plan_until = now + .6;
            }
            return {};
        }
        if (next.screen == Screen::Card || next.screen == Screen::Plan) {
            if (!popup.drawn || !focused)
                return {};
            popup.move(next, keys, edge, now);
            if (next.screen == Screen::Plan)
                return {};
            if (edge != Accept || (keys & (Left | Right | Down | Up)))
                return {};
            return tap(popup.cursor, now);
        }
        if (!edge || next.screen == Screen::Hidden || next.screen == Screen::Songs)
            return {};
        const int count = next.screen == Screen::Style ? 2 : next.screen == Screen::Lane ? 3 : 1;
        if (edge & (Left | Right)) {
            if ((edge & (Left | Right)) != (Left | Right))
                choice = (choice + (edge & Right ? 1 : count - 1)) % count;
            return {};
        }
        if (edge == Back && next.screen == Screen::Tutorial && next.page > 0)
            point = {400, 910};
        else if (edge == Accept) {
            switch (next.screen) {
            case Screen::Start:
            case Screen::Tutorial:
                point = {400, 620};
                break;
            case Screen::Board:
                point = {400, 650};
                break;
            case Screen::Guest:
                point = {400, 1095};
                break;
            case Screen::Style:
                point = {400, choice == 0 ? 460 : 860};
                break;
            case Screen::Lane:
                point = {400, 440 + choice * 290};
                break;
            default:
                return {};
            }
        } else
            return {};
        return tap(point, now);
    }
};

// The native PIN poll uses a cabinet scan code, independent of the shuffled
// on-screen buttons. Prefer a real keypad event and only supply a PC fallback
// on release for keys the cabinet did not report. Overlapping presses must
// be delivered in press order even if the second key is released first.
struct Numpad {
    struct Press {
        unsigned digit;
        bool released;
    };
    Press pending[10]{};
    unsigned down = 0, count = 0;
    int page = 0;
    void consume(unsigned index) {
        for (unsigned i = index + 1; i < count; ++i)
            pending[i - 1] = pending[i];
        pending[--count] = {};
    }
    int poll(int panel, unsigned held, int native) {
        constexpr int scan[]{0, 1, 5, 9, 2, 6, 10, 3, 7, 11};
        if (page != panel || !panel) {
            *this = {};
            page = panel;
            down = held;
            return native;
        }
        for (unsigned i = 0; i < count; ++i)
            if (!(held & (1u << pending[i].digit)))
                pending[i].released = true;
        for (unsigned i = 0; i < 10 && count < std::size(pending); ++i)
            if ((held & ~down) & (1u << i))
                pending[count++] = {i, false};
        down = held;
        if (native >= 0) {
            for (unsigned i = 0; i < count; ++i)
                if (scan[pending[i].digit] == native) {
                    consume(i);
                    break;
                }
            return native;
        }
        if (!count || !pending[0].released)
            return native;
        const int code = scan[pending[0].digit];
        consume(0);
        return code;
    }
};
ExtraHook keypad_hook();
void update_login();
void update();
void draw(IDirect3DDevice9* device, IDirect3DSurface9* destination);
void reset();
} // namespace gd::navigation
