#pragma once
#include "inline_hook.h"
#include "mod.h"
#include <atomic>

namespace gd::guitar {
// Spice SDK v0.1 with the optional v0.2 toast. Only the button reader is required.
// Keep the SDK optional so the same DLL also runs on older Spice installations.
using ButtonReader = int(__cdecl*)(uint32_t, bool*, float*);
using AnalogReader = int(__cdecl*)(uint32_t, float*);
using Toast = int(__cdecl*)(int, const char*);
using SdkInit = int(__cdecl*)(uint32_t, void(__cdecl*)(), void*);
struct Sdk {
    uint32_t size = sizeof(Sdk);
    void* info[3]{};
    ButtonReader button = nullptr;
    void* set_button = nullptr;
    AnalogReader analog = nullptr;
    void* remaining[7]{};
    Toast toast = nullptr;
};
static_assert(offsetof(Sdk, button) == 32 && offsetof(Sdk, analog) == 48 && offsetof(Sdk, toast) == 112);
inline std::atomic<ButtonReader> reader{};
inline std::atomic<AnalogReader> axes{};
inline std::atomic<Toast> toast{};
inline void __cdecl disconnect() {
    reader.store(nullptr);
    axes.store(nullptr);
    toast.store(nullptr);
}
inline int connect(SdkInit init) {
    Sdk sdk;
    if (!init || init(0, disconnect, &sdk) || !sdk.button)
        return 1;
    toast.store(sdk.toast);
    axes.store(sdk.analog);
    reader.store(sdk.button);
    return 0;
}

// SPICE_SDK_GITADORA_BUTTONS. Map the five fret positions directly to the
// native mask. Picks have direction bits and a separate judgment trigger.
enum Button : uint32_t { Start = 27, PickUp = 39, PickDown, Red, Green, Blue, Yellow, Pink, WailUp = 48, WailDown };
struct PlayerInput {
    unsigned previous = 0;
    double join_until = 0;
    bool ready = false;
    bool sample(ButtonReader read, bool title, double now, unsigned& mask) {
        constexpr Button buttons[] = {Red, Green, Blue, Yellow, Pink, PickUp, PickDown, Start, WailUp, WailDown};
        unsigned raw = 0;
        mask = 0;
        for (unsigned i = 0; i < std::size(buttons); ++i) {
            bool down = false;
            if (!read || read(buttons[i], &down, nullptr) != 0) {
                *this = {};
                return false;
            }
            raw |= unsigned(down) << i;
        }
        const unsigned edge = ready ? raw & ~previous : 0;
        ready = true;
        previous = raw;
        if (title && (edge & 0x80))
            join_until = now + 5;
        mask = raw & 0x7f;
        if (edge & 0x60)
            mask |= 0x80;
        return true;
    }
    std::array<int, 3> tilt(AnalogReader read) const {
        // The game samples signed accelerometer values scaled by 16. A
        // digital tilt overrides the axes as it does on Spice's J33I path.
        if ((previous & 0x300) == 0x100)
            return {0, -3023, 0};
        if ((previous & 0x300) == 0x200)
            return {-3023, 3024, 0};
        std::array<int, 3> value{};
        if (ready && read) {
            for (unsigned i = 0; i < value.size(); ++i) {
                float a = .5f;
                if (read(4 + i, &a) == 0 && a >= 0 && a <= 1) {
                    const int raw = int((a - .5f) * 378);
                    value[i] = raw * 16 + (raw < 0);
                }
            }
        }
        if (value == std::array<int, 3>{})
            value[0] = -3023;
        return value;
    }
    bool consume_join(double now) {
        const bool joined = ready && now < join_until;
        join_until = 0;
        return joined;
    }
};
inline PlayerInput player;
inline bool hud_ready = false, admitted = false;
inline bool second_login = false;
inline bool second_options = false;
inline bool options_open = false;

// The shared navigation code also runs with all two-player hooks absent.
inline bool p2_controls(bool settings = false) {
    return config.guitar_two_player && admitted && (second_login || (settings && second_options));
}

// Replay the native pointer advance and comparison. On Guitar only, pass
// the second sample through the same held/edge calculation as the first.
// Both slots then follow native menu, judgment and result processing.
inline void input_tail(InlineContext& c) {
    const auto& p = target::get();
    c.rsi += target::layout::guitar_input_stride;
    c.cmp32(uint32_t(c.rbp), 1);
    if (c.rbp != 1 || memory<uint32_t>(p.cabinet_instrument) != 1 || memory<uint32_t>(p.entry_machine) != 3)
        return;
    const auto attract = memory<uint32_t>(p.attract_state);
    unsigned mask = 0;
    const bool before = player.ready;
    const double until = player.join_until;
    const bool title = attract >= 0x16 && attract <= 0x1c;
    if (title)
        second_login = false;
    player.sample(reader.load(), title && hud_ready, seconds(), mask);
    if (before != player.ready)
        log("Guitar P2 SDK input %s", player.ready ? "ready" : "unavailable");
    if (player.join_until > until) {
        log("Guitar P2 requested entry");
        if (auto show = toast.load())
            show(0, "Guitar P2 ready. Start now for two players (2 credits).");
    }
    const bool active = admitted && !title && player.ready;
    if (!active)
        mask = 0;
    // The native settings panel accepts commands from either guitar and
    // waits for both pink confirmations. Route other actions only from its
    // owner and let both native confirmations follow the owner's pink.
    if (admitted && options_open) {
        auto& held = memory<unsigned>(p.p1_instrument_input);
        auto& pressed = memory<unsigned>(p.p1_instrument_input + target::layout::navigation::instrument_presses);
        if (second_options) {
            held = mask & 16;
            pressed = (mask & *reinterpret_cast<unsigned*>(c.rsi)) & 16;
        } else {
            mask = held & 16;
        }
    }
    const auto tilt = active ? player.tilt(axes.load()) : std::array<int, 3>{-3023, 0, 0};
    for (unsigned i = 0; i < tilt.size(); ++i)
        memory<int>(p.guitar_p2_tilt + i * sizeof(int)) = tilt[i];
    if (tilt[1] / 50 < -34)
        mask |= 0x8000;
    // The pick bit is already edge-triggered. Retain alternating strums
    // on consecutive polls when the native fold masks held buttons.
    if (mask & 0x80)
        *reinterpret_cast<unsigned*>(c.rsi) |= 0x80;
    c.rdi = mask;
    c.r14 = 0;
    c.ip = reinterpret_cast<uintptr_t>(at(p.guitar_input_fold));
}
} // namespace gd::guitar
