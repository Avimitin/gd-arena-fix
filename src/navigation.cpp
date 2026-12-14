#include "navigation.h"
#include "fast_login.h"
#include "guitar_input.h"
#include "routing_present.h"
#include <wrl/client.h>

namespace gd::navigation {
namespace {
namespace layout = target::layout::navigation;
Navigator nav;
bool volume_available = false;

template <class T> T field(const void* base, size_t offset = 0) {
    return *reinterpret_cast<const T*>(static_cast<const uint8_t*>(base) + offset);
}

Prompt detect() {
    const auto& p = target::get();
    const auto attract = field<int>(at(p.attract_state));
    const auto action = at(p.common_action);
    const bool enabled = field<uint8_t>(action) && field<uint8_t>(action, layout::action_active) &&
                         field<int>(action, layout::action_state) == 2;
    volume_available = field<uint8_t>(at(p.volume_visible)) && field<uint8_t>(at(p.volume_enabled));
    if (volume_available && field<uint8_t>(at(p.volume_open)))
        return {Screen::Volume};
    if (field<uint8_t>(at(p.volume_visible)) && field<uint8_t>(at(p.volume_blocking)))
        return {};
    if (attract >= 0x16 && attract <= 0x1c && enabled)
        return {Screen::Start};
    if (attract != 0)
        return {};
    const int entry = field<int>(at(p.entry_panel));
    if (field<uint8_t>(at(p.entry_touch_enabled)) && field<uint8_t>(at(p.entry_gate))) {
        // These panels only offer Skip. Avoid a one-frame popup and
        // consuming a fresh press while the native callback closes them.
        if (config.fast_login && (entry == 4 || entry == 7 || entry == 9 || entry == 11))
            return {};
        if (entry == 1)
            return {Screen::Guest};
        if (entry == 3 || entry == 11)
            return {Screen::EntryChoice, entry};
        if (entry == 2)
            return {Screen::Status, entry};
        if (entry >= 4 && entry <= 8)
            return {Screen::Card, entry};
        if (entry == 9)
            return {Screen::Board};
        if (entry == 0 && field<void*>(at(p.entry_owner))) {
            const int step =
                field<int>(at(p.entry_step_p1), guitar::second_login ? target::layout::login::payment_stride : 0);
            if (step == 18)
                return {Screen::Plan};
            // Guest and paid flows converge at the native Main caution.
            // Restrict the extra status surface to payment processing.
            if (step >= 23 && step <= 25)
                return {Screen::Status, step};
        }
    }
    if (entry != 0)
        return {};
    const auto owner = field<void*>(at(p.selection_owner));
    if (!owner) {
        // The game retains the panel flag and phase after a song. Only accept
        // holds while the native phase-5 update is actually advancing.
        static uint32_t last_frame = 0;
        static double active_until = 0;
        const auto frame = field<uint32_t>(at(p.play_frame));
        const double now = seconds();
        if (frame != last_frame) {
            last_frame = frame;
            active_until = now + .1;
        }
        if (now >= active_until || field<int>(at(p.play_sequence)) != 5 || !field<uint8_t>(at(p.play_panel)))
            return {};
        const auto rules = field<void*>(at(p.play_rules));
        if (!rules)
            return {};
        const bool timed = field<uint8_t>(rules, layout::timed_mode) != 0;
        const bool restart = timed && field<uint8_t>(rules, layout::can_restart) && field<int>(at(p.play_ticks)) > 0 &&
                             !field<uint8_t>(at(p.restart_blocked));
        return {Screen::Playing, restart ? 2 : timed ? 1 : 0};
    }
    const int mode = field<int>(owner, target::layout::selection::input_mode);
    const int stage = field<int>(owner, target::layout::selection::stage);
    if (stage == 7 && mode == 2) {
        auto controller = field<void*>(owner, layout::touch_controller);
        if (!controller || !field<void*>(controller, layout::touch_receiver))
            return {};
        const int state = field<int>(controller, layout::touch_state);
        if (state == 10)
            return {Screen::Settings};
        if (state >= 1 && state <= 9)
            return {Screen::Songs, state};
    }
    if (mode != 7)
        return {};
    if (stage == 3) {
        const auto style = field<void*>(owner, layout::style);
        if (!style || field<uint8_t>(style, layout::style_busy))
            return {};
        const int phase = field<int>(style, layout::style_phase);
        if (phase == 0 && field<uint8_t>(style, layout::touch_ready))
            return {Screen::Style};
        if (phase == 1 && enabled)
            return {Screen::Tutorial, field<int>(style, layout::tutorial_page)};
    } else if (stage == 4) {
        const auto lane = field<void*>(owner, layout::lane);
        if (lane && !field<uint8_t>(lane, layout::lane_busy) && field<int>(lane, layout::lane_phase) == 0 &&
            field<uint8_t>(lane, layout::touch_ready))
            return {Screen::Lane};
    }
    return {};
}

bool focused() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId() && !(GetAsyncKeyState(VK_MENU) & 0x8000) &&
           !(GetAsyncKeyState(VK_CONTROL) & 0x8000);
}
using PollKeypad = int(__fastcall*)(unsigned);
PollKeypad original_keypad;
thread_local Numpad numpad;
int __fastcall poll_keypad(unsigned player) {
    const int native = original_keypad(player);
    if (player != unsigned(guitar::second_login))
        return native;
    const auto& p = target::get();
    const auto page = field<int>(at(p.entry_panel));
    if ((page != 6 && page != 8) || !field<uint8_t>(at(p.entry_touch_enabled)) || !field<uint8_t>(at(p.entry_gate)) ||
        !focused()) {
        numpad = {};
        return native;
    }
    unsigned held = 0;
    for (unsigned digit = 0; digit < 10; ++digit)
        if (GetAsyncKeyState(VK_NUMPAD0 + digit) & 0x8000)
            held |= 1u << digit;
    return numpad.poll(page, held, native);
}
struct Main {
    IDirect3DDevice9* device;
    IDirect3DSurface9* image;
    int width, height;
    RECT pixels(RECT r) const {
        return {MulDiv(r.left, width, 1920), MulDiv(r.top, height, 1080), MulDiv(r.right, width, 1920),
                MulDiv(r.bottom, height, 1080)};
    }
    void fill(RECT r, D3DCOLOR color) const {
        auto dest = pixels(r);
        if (dest.left < dest.right && dest.top < dest.bottom)
            device->ColorFill(image, &dest, color);
    }
    void border(RECT r, LONG t, D3DCOLOR c) const {
        const auto [l, y, b, d] = r;
        fill({l, y, b, y + t}, c);
        fill({l, d - t, b, d}, c);
        fill({l, y + t, l + t, d - t}, c);
        fill({b - t, y + t, b, d - t}, c);
    }
    void focus(RECT r, int thickness = 5) const {
        InflateRect(&r, thickness + 2, thickness + 2);
        border(r, thickness + 2, D3DCOLOR_XRGB(35, 11, 74));
        InflateRect(&r, -2, -2);
        border(r, thickness, nav.pressed ? D3DCOLOR_XRGB(105, 255, 243) : D3DCOLOR_XRGB(255, 222, 15));
        InflateRect(&r, -thickness, -thickness);
        border(r, 2, D3DCOLOR_XRGB(255, 255, 255));
    }
    bool copy(IDirect3DSurface9* touch, RECT source, RECT dest) const {
        RECT scaled = pixels(dest);
        return SUCCEEDED(device->StretchRect(touch, &source, image, &scaled, D3DTEXF_LINEAR));
    }
    void progress(RECT r, double ratio) const {
        fill(r, D3DCOLOR_XRGB(28, 19, 61));
        r.right = r.left + LONG((r.right - r.left) * std::clamp(ratio, 0., 1.));
        fill(r, D3DCOLOR_XRGB(255, 211, 0));
    }
};

// Rotate the two native fret arrows into the empty blue/yellow slots.
// Sample a small strip once after the Settings legend fades in. A missing
// or different legend leaves Main untouched, including on DrumMania.
using Microsoft::WRL::ComPtr;
ComPtr<IDirect3DSurface9> arrows;
double next_sample = 0;

Instrument cabinet_instrument() {
    // VER_GAME initializes the cabinet before login. The play session
    // receives a copy only after entry, so it cannot identify the PIN pad.
    return field<Instrument>(at(target::get().cabinet_instrument));
}
bool capture_arrows(const Main& main) {
    constexpr int side = 68, stride = 90;
    D3DSURFACE_DESC desc{};
    if (FAILED(main.image->GetDesc(&desc)) || (desc.Format != D3DFMT_X8R8G8B8 && desc.Format != D3DFMT_A8R8G8B8))
        return false;
    auto device = main.device;
    ComPtr<IDirect3DSurface9> source, staging, result;
    const RECT crop = main.pixels({98, 936, 177, 970});
    if (FAILED(device->CreateRenderTarget(side + stride, side, desc.Format, D3DMULTISAMPLE_NONE, 0, TRUE, &source,
                                          nullptr)) ||
        FAILED(device->StretchRect(main.image, &crop, source.Get(), nullptr, D3DTEXF_LINEAR)) ||
        FAILED(device->CreateOffscreenPlainSurface(side * 2, side, desc.Format, D3DPOOL_SYSTEMMEM, &staging, nullptr)))
        return false;
    D3DLOCKED_RECT src{}, dst{};
    if (FAILED(source->LockRect(&src, nullptr, D3DLOCK_READONLY)))
        return false;
    if (FAILED(staging->LockRect(&dst, nullptr, 0))) {
        source->UnlockRect();
        return false;
    }
    int accents[2]{};
    for (int i = 0; i < 2; ++i) {
        for (int y = 0; y < side; ++y) {
            auto row = reinterpret_cast<const DWORD*>(static_cast<BYTE*>(src.pBits) + y * src.Pitch) + i * stride;
            for (int x = 0; x < side; ++x) {
                DWORD pixel = row[x];
                const int r = (pixel >> 16) & 255, g = (pixel >> 8) & 255, b = pixel & 255;
                // Preserve the common navy outline, white fill and background.
                if (!i && r > g + 12 && r > b + 12) {
                    pixel = D3DCOLOR_XRGB(b, g, r);
                    ++accents[i];
                } else if (i && g > r + 12 && g > b + 12) {
                    pixel = D3DCOLOR_XRGB(g, g, b);
                    ++accents[i];
                }
                auto out = reinterpret_cast<DWORD*>(static_cast<BYTE*>(dst.pBits) + (side - 1 - x) * dst.Pitch);
                out[i * side + y] = pixel;
            }
        }
    }
    staging->UnlockRect();
    source->UnlockRect();
    if (accents[0] < 60 || accents[1] < 60)
        return false;
    if (FAILED(
            device->CreateRenderTarget(side * 2, side, desc.Format, D3DMULTISAMPLE_NONE, 0, FALSE, &result, nullptr)) ||
        FAILED(device->UpdateSurface(staging.Get(), nullptr, result.Get(), nullptr)))
        return false;
    arrows = std::move(result);
    return true;
}
void draw_arrows(const Main& main) {
    if (!arrows) {
        if (seconds() < next_sample)
            return;
        next_sample = seconds() + .5;
        if (!capture_arrows(main))
            return;
    }
    main.copy(arrows.Get(), {0, 0, 68, 68}, {187, 936, 221, 970});
    main.copy(arrows.Get(), {68, 0, 136, 68}, {232, 936, 266, 970});
}

RECT map_rect(RECT rect, RECT source, RECT dest) {
    auto x = [&](LONG u) {
        return dest.left + MulDiv(u - source.left, dest.right - dest.left, source.right - source.left);
    };
    auto y = [&](LONG v) {
        return dest.top + MulDiv(v - source.top, dest.bottom - dest.top, source.bottom - source.top);
    };
    return {x(rect.left), y(rect.top), x(rect.right), y(rect.bottom)};
}
RECT control_bounds(Prompt prompt, POINT cursor) {
    const auto [x, y] = cursor;
    if (prompt.screen == Screen::Plan)
        return {83, y - 68, 710, y + 68};
    if (prompt.screen == Screen::Guest && y > 1178)
        return {x - 64, 1190, x + 64, 1269};
    if (prompt.screen == Screen::Guest || prompt.page == 4 || prompt.page == 7)
        return {268, 1046, 528, 1144};
    if (prompt.page == 5)
        return {x - 128, 1046, x + 128, 1144};
    if (y > 1000)
        return {268, y - 50, 528, y + 50};
    const bool login = prompt.page == 8;
    if (y == (login ? 752 : 923) && x > (login ? 439 : 282))
        return {login ? 506 : 348, y - 49, login ? 720 : 562, y + 49};
    return {x - 49, y - 49, x + 49, y + 49};
}
bool draw_original(const Main& main) {
    std::array<IDirect3DSurface9*, routing::role_count> sources{};
    std::string error;
    if (!routing::detail::read_game_sources(sources, error))
        return false;
    auto touch = sources[size_t(routing::Role::Touch)];
    D3DSURFACE_DESC desc{};
    if (!touch || FAILED(touch->GetDesc(&desc)) || desc.Width != 800 || desc.Height != 1280)
        return false;
    const auto screen = nav.prompt.screen;
    if (screen == Screen::Playing) {
        const LONG x = nav.hold == Navigator::Hold::Retry ? 600 : nav.prompt.page ? 200 : 400;
        if (!main.copy(touch, {x - 180, 80, x + 180, 252}, {1480, 840, 1840, 1012}))
            return false;
        main.progress({1480, 1012, 1840, 1024}, nav.progress);
        return true;
    }
    if (screen == Screen::Settings || screen == Screen::Volume || screen == Screen::EntryChoice) {
        const bool full_panel = screen != Screen::Volume;
        const RECT src = full_panel ? RECT{0, 0, 800, 1280} : RECT{0, 800, 540, 1280};
        const RECT dest = full_panel ? RECT{1290, 65, 1890, 1025} : RECT{40, 555, 580, 1035};
        if (!main.copy(touch, src, dest))
            return false;
        // Guitar settings already highlight the native fret/pick selection.
        // Drum hits move the simulated touch cursor, so show its position.
        if (screen == Screen::Settings && cabinet_instrument() == Instrument::Guitar)
            return true;
        const auto [x, y] = nav.popup.cursor;
        const LONG r = full_panel ? 18 : 32;
        main.focus(map_rect({x - r, y - r, x + r, y + r}, src, dest), 3);
        return true;
    }
    if (screen == Screen::Tutorial) {
        if (!main.copy(touch, {200, 500, 600, 775}, {1630, 745, 1870, 910}))
            return false;
        if (nav.prompt.page)
            main.copy(touch, {268, 862, 528, 962}, {1659, 920, 1841, 990});
        return true;
    }
    if (screen == Screen::Board)
        return main.copy(touch, {268, 604, 528, 704}, {830, 866, 1090, 966});
    // The full-size cabinet illustration on Main is just a pointer to
    // SMALL. Replace it with the live entry controls. Never cache PIN pixels.
    const bool login = screen == Screen::Card && nav.prompt.page == 8;
    const bool keypad = login || (screen == Screen::Card && nav.prompt.page == 6);
    const RECT area{535, 65, 1385, 1015};
    main.fill(area, D3DCOLOR_XRGB(24, 20, 49));
    main.border(area, 4, D3DCOLOR_XRGB(119, 79, 226));
    RECT source{48, 144, 752, 1178}, dest{644, 74, 1276, 1005};
    if (screen == Screen::Guest) {
        source = {48, 144, 752, 1280};
        dest = {672, 74, 1248, 1005};
    }
    if (keypad) {
        // Keep the prompt, masked slots and randomised keypad together.
        // Relocate Cancel below the keyboard and leave out the user-code row.
        source = {58, 150, 742, login ? 820 : 995};
        const int w = login ? 800 : 662, h = MulDiv(source.bottom - source.top, w, 684);
        dest = {960 - w / 2, 87, 960 + w / 2, 87 + h};
        if (!main.copy(touch, source, dest))
            return false;
        RECT cancel_src = login ? RECT{268, 1060, 528, 1160} : RECT{268, 1045, 528, 1145};
        RECT cancel_dest{830, 896, 1090, 996};
        if (!main.copy(touch, cancel_src, cancel_dest))
            return false;
        if (nav.popup.cursor.y > 1000) {
            main.focus(cancel_dest, 4);
            return true;
        }
    } else if (!main.copy(touch, source, dest))
        return false;
    if (screen == Screen::Status)
        return true;
    auto box = map_rect(control_bounds(nav.prompt, nav.popup.cursor), source, dest);
    main.focus(box, 4);
    if (nav.hold == Navigator::Hold::Plan)
        main.progress({box.left, box.bottom - 8, box.right, box.bottom}, nav.progress);
    else if (nav.drum_plan_until > 0)
        main.progress({box.left, box.bottom - 8, box.right, box.bottom}, .5);
    return true;
}
} // namespace

ExtraHook keypad_hook() {
    return {at(target::get().keypad_poll.address), reinterpret_cast<void*>(poll_keypad),
            reinterpret_cast<void**>(&original_keypad)};
}
void update_login() {
    const auto& p = target::get();
    if (const auto owner = field<uint8_t*>(at(p.entry_owner)))
        fast_login::update(owner, p, at);
}

void update() {
    const bool focus = focused();
    unsigned keys = focus ? config.keys.sample([](int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; }) : ~0u;
    const auto next = detect();
    if (!focus || next.screen != Screen::Card)
        numpad = {};
    const bool p2 = guitar::second_login || (next.screen == Screen::Settings && guitar::second_options);
    const auto controls = at(target::get().p1_instrument_input + (p2 ? target::layout::guitar_input_stride : 0));
    const CabinetInput input{cabinet_instrument(), field<unsigned>(controls),
                             field<unsigned>(controls, layout::instrument_presses)};
    // The instrument's native pick can accept Rookie before a synthetic
    // touch arrives. Give the pair a pick-free path on shared prompts.
    if (focus && input.instrument == Instrument::Guitar && config.guitar_two_player && guitar::admitted &&
        (next.screen == Screen::Style || next.screen == Screen::Lane || next.screen == Screen::Tutorial)) {
        const unsigned held = guitar::player.previous;
        keys |= held & CabinetInput::red ? Left : 0u;
        keys |= held & CabinetInput::green ? Right : 0u;
        keys |= held & 0x80 ? Accept : 0u; // raw P2 Start
    }
    if (input.instrument == Instrument::Guitar && next.screen == Screen::Settings &&
        nav.prompt.screen != Screen::Settings)
        next_sample = seconds() + .4;
    const auto timer = at(target::get().premium_timer);
    const bool premium = next.screen == Screen::Songs && field<uint8_t>(timer) &&
                         field<uint8_t>(timer, layout::action_active) && field<int>(timer, layout::action_state) == 3 &&
                         field<int>(timer, layout::premium_progress) < 60;
    routing::send_native_pointer(nav.step(next, keys, focus, seconds(), premium, volume_available, input));
}

void draw(IDirect3DDevice9* device, IDirect3DSurface9* destination) {
    const auto screen = nav.prompt.screen;
    nav.popup.drawn = false;
    if (screen == Screen::Hidden || screen == Screen::Start ||
        (screen == Screen::Playing && nav.hold == Navigator::Hold::None) ||
        (screen == Screen::Songs && nav.hold != Navigator::Hold::Exit && !nav.exiting))
        return;
    D3DSURFACE_DESC desc{};
    if (FAILED(destination->GetDesc(&desc)))
        return;
    const Main main{device, destination, int(desc.Width), int(desc.Height)};
    switch (screen) {
    case Screen::Style: {
        const LONG x = nav.choice ? 974 : 404;
        main.focus({x, 311, x + 543, 786}, 8);
        break;
    }
    case Screen::Lane: {
        const LONG x = 135 + nav.choice * 554;
        main.focus({x, 299, x + 539, 817}, 7);
        break;
    }
    case Screen::Songs: {
        const auto timer = at(target::get().premium_timer);
        const double amount = nav.exiting ? .5 + field<int>(timer, layout::premium_progress) / 120. : .5 * nav.progress;
        main.progress({1700, 112, 1900, 126}, amount);
        break;
    }
    default:
        nav.popup.drawn = draw_original(main);
        if (nav.popup.drawn && screen == Screen::Settings && cabinet_instrument() == Instrument::Guitar)
            draw_arrows(main);
        break;
    }
}
void reset() {
    arrows.Reset();
    numpad = {};
    if (nav.pressed)
        routing::send_native_pointer({routing::InputEvent::Up, nav.point});
    nav = {};
}
} // namespace gd::navigation
