#pragma once
#include "inline_hook.h"
#include "mod.h"
#include "note_diagnostics.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <mutex>
#include <vector>

namespace gd::guitar {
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
    reader.store(nullptr), axes.store(nullptr), toast.store(nullptr);
}
inline constexpr auto connect = [](SdkInit init) {
    Sdk sdk;
    return (!init || init(0, disconnect, &sdk) || !sdk.button)
               ? 1
               : (toast.store(sdk.toast), axes.store(sdk.analog), reader.store(sdk.button), 0);
};
enum Button : uint32_t { Start = 27, PickUp = 39, PickDown, Red, Green, Blue, Yellow, Pink, WailUp = 48, WailDown };
struct PlayerInput {
    unsigned previous = 0, previous_mask = 0;
    bool ready = false, start_pressed = false;
    bool sample(ButtonReader rd, unsigned& mask) {
        constexpr Button btns[]{Red, Green, Blue, Yellow, Pink, PickUp, PickDown, Start, WailUp, WailDown};
        unsigned raw = mask = 0;
        for (unsigned i = 0; i < std::size(btns); ++i) {
            bool dn = false;
            if (!rd || rd(btns[i], &dn, nullptr) != 0)
                return *this = {}, false;
            raw |= unsigned(dn) << i;
        }
        const unsigned edge = ready ? raw & ~previous : 0;
        start_pressed = (edge & 0x80) != 0;
        ready = true;
        previous = raw;
        mask = (raw & 0x7f) | ((edge & 0x60) ? 0x80 : 0);
        return true;
    }
    std::array<int, 3> tilt(AnalogReader rd) const {
        if ((previous & 0x300) == 0x100 || (previous & 0x300) == 0x200)
            return (previous & 0x300) == 0x100 ? std::array{0, -3023, 0} : std::array{-3023, 3024, 0};
        std::array<int, 3> val{};
        for (unsigned i = 0; ready && rd && i < 3; ++i) {
            float a = .5f;
            (void)(rd(4 + i, &a) == 0 && a >= 0 && a <= 1 &&
                   (val[i] = int((a - .5f) * 378) * 16 + (int((a - .5f) * 378) < 0), 1));
        }
        return (void)(val == std::array<int, 3>{} && (val[0] = -3023)), val;
    }
};
inline PlayerInput player;

enum class LoginPhase : uint8_t { WaitingFirst, ClaimingSide, Active, Done };

inline constexpr int pin_grid_keycode(int cell) noexcept {
    constexpr std::array<int, 12> map{1, 5, 9, 2, 6, 10, 3, 7, 11, 8, 0, 4};
    return (cell >= 0 && cell < 12) ? map[size_t(cell)] : -1;
}
// Invert the game's shuffled ten buttons. digits[button] holds the digit (0..9)
// shown on that button, in touch order: bottom row first, left to right, then
// each row above it left to right. On success by_digit[d] is the button index
// to touch for digit d. Rejects null input, out-of-range values and duplicates.
inline constexpr bool pin_button_indices(const int* digits, std::array<int, 10>& by_digit) noexcept {
    if (!digits)
        return false;
    unsigned seen = 0;
    std::array<int, 10> out{};
    for (int button = 0; button < 10; ++button) {
        const int d = digits[button];
        if (d < 0 || d > 9 || (seen & (1u << d)) != 0)
            return false;
        seen |= 1u << d;
        out[size_t(d)] = button;
    }
    by_digit = out;
    return true;
}
inline constexpr int step_pin_cursor(int cur, int dx, int dy) noexcept {
    cur = std::clamp(cur, 0, 11);
    const int col = std::clamp((cur % 3) + dx, 0, 2);
    const int row = std::clamp((cur / 3) + dy, 0, 3);
    return row * 3 + col;
}
inline constexpr int step_plan_cursor(int cur, int dy, int count) noexcept {
    return count <= 0 ? 0 : std::clamp(cur + dy, 0, count - 1);
}
// The native list can leave zero-filled slots between credit Light and Cancel.
// Keep the native index for committing each visible row. Zero before Light is Standard.
inline constexpr int plan_rows(const int* ids, int count, int (&indices)[6]) noexcept {
    int rows = 0;
    bool after_light = false;
    for (int i = 0; i < std::min(count, 6); ++i) {
        const int id = ids[i];
        if (after_light && id == 0)
            continue;
        indices[rows++] = i;
        if (id == 6)
            break;
        if (id == 5)
            after_light = true;
    }
    return rows;
}
// The touch screen is shared. Only copy artwork for the current player's step.
inline constexpr int native_entry_page(int dispatcher, int card, int reg, int pin, int pay, int plan) noexcept {
    if (dispatcher == 3 && (card == 10 || card == 12))
        return card == 10 ? 4 : 5;
    if (dispatcher == 7 && (reg == 1 || reg == 3))
        return 6;
    if (dispatcher == 8 && pin == 1)
        return 8;
    if (dispatcher == 14 && pay == 18 && (plan == 7 || plan == 8))
        return 0;
    return -1;
}
inline constexpr int plan_touch_y(int native_index) noexcept {
    constexpr int y[]{315, 465, 615, 765, 915, 1075};
    return native_index >= 0 && native_index < 6 ? y[native_index] : -1;
}
inline constexpr bool plan_option_enabled(int opt_id, bool checked_in, bool multi, int coin_light, int coin_std,
                                          int coin_pf10, int coin_pf15) noexcept {
    switch (opt_id) {
    case 6:
        return true; // Cancel
    case 5:
        return coin_light != 0; // Light (1 Credit)
    case 0:
        return checked_in || coin_std != 0; // Standard
    case 1:
        return checked_in; // Light (PASELI)
    case 3:
        return !multi && (checked_in || coin_pf10 != 0); // PFree 10m
    case 4:
        return !multi && (checked_in || coin_pf15 != 0); // PFree 15m
    default:
        return false;
    }
}
inline constexpr bool should_allow_three_player_session(bool two_player, bool admitted_2p,
                                                        bool dm_peer_linked) noexcept {
    return two_player && admitted_2p && dm_peer_linked;
}

struct PlayerCardInfo {
    char name[64]{};
    char title[64]{};
    int skill = 0;
    bool valid = false;
};

struct EntryUiState {
    int msg_id[2]{};
    int pin_cursor[2]{0, 0};
    int plan_cursor[2]{0, 0};
    int plan_commit_pending[2]{-1, -1};
    std::array<std::vector<int>, 2> keypad_queue{};
    std::array<unsigned, 2> prev_held{};
    std::array<bool, 2> prev_start{};
    std::array<double, 2> repeat_at{};
    PlayerCardInfo player_info[2]{};
    mutable std::mutex queue_mutex;

    void reset() noexcept {
        std::lock_guard<std::mutex> g(queue_mutex);
        msg_id[0] = msg_id[1] = 0;
        pin_cursor[0] = pin_cursor[1] = 0;
        plan_cursor[0] = plan_cursor[1] = 0;
        plan_commit_pending[0] = plan_commit_pending[1] = -1;
        keypad_queue[0].clear();
        keypad_queue[1].clear();
        prev_held = {};
        prev_start = {};
        repeat_at = {};
        player_info[0] = {};
        player_info[1] = {};
    }
    void push_keypad(unsigned slot, int code) {
        if (slot >= 2 || code < 0)
            return;
        std::lock_guard<std::mutex> g(queue_mutex);
        keypad_queue[slot].push_back(code);
    }
    int pop_keypad(unsigned slot) {
        if (slot >= 2)
            return -1;
        std::lock_guard<std::mutex> g(queue_mutex);
        auto& q = keypad_queue[slot];
        if (q.empty())
            return -1;
        const int code = q.front();
        q.erase(q.begin());
        return code;
    }
};
inline EntryUiState entry_ui;

struct LoginCoordinator {
    LoginPhase phase = LoginPhase::WaitingFirst;
    int first_owner = -1;
    std::array<uint8_t, target::layout::card_slot_uid_bytes> first_uid{};
    int latched_kind = 0;
    bool first_had_card = false;
    bool card_latched = false;
    std::array<bool, 2> card_pending{};
    bool reader0_handoff = false;
    bool need_arm_handoff = false;
    int claim_grace_frames = 0;
    bool p1_chord_latched = false;
    bool p2_chord_latched = false;
    bool p1_start_latched = false;
    bool p2_start_latched = false;

    void reset() noexcept { *this = {}; }
    int second_owner() const noexcept { return first_owner == 0 ? 1 : (first_owner == 1 ? 0 : -1); }
    static bool is_pink_pick(unsigned held) noexcept { return (held & 0x10u) != 0 && (held & 0x60u) != 0; }
    bool is_duplicate_uid(const uint8_t* uid) const noexcept {
        return first_had_card && uid && std::memcmp(uid, first_uid.data(), first_uid.size()) == 0;
    }
    void latch_first_card(const uint8_t* uid, int kind) noexcept {
        if (uid)
            std::memcpy(first_uid.data(), uid, first_uid.size());
        else
            first_uid = {};
        latched_kind = kind;
        first_had_card = true;
        card_latched = true;
        phase = LoginPhase::ClaimingSide;
    }
    void choose_side(int side) noexcept {
        first_owner = side;
        phase = LoginPhase::Active;
        claim_grace_frames = 30;
        card_pending[0] = (side == 0 && card_latched);
        card_pending[1] = (side == 1 && card_latched);
    }
    int on_claim_inputs(unsigned p1_held, unsigned p2_held, bool p1_start = false, bool p2_start = false) noexcept {
        const bool p1_chord = is_pink_pick(p1_held);
        const bool p2_chord = is_pink_pick(p2_held);
        if (phase != LoginPhase::ClaimingSide) {
            p1_chord_latched = p1_chord;
            p2_chord_latched = p2_chord;
            p1_start_latched = p1_start;
            p2_start_latched = p2_start;
            return -1;
        }
        const bool p1_fire = (p1_chord && !p1_chord_latched) || (p1_start && !p1_start_latched);
        const bool p2_fire = (p2_chord && !p2_chord_latched) || (p2_start && !p2_start_latched);
        p1_chord_latched = p1_chord;
        p2_chord_latched = p2_chord;
        p1_start_latched = p1_start;
        p2_start_latched = p2_start;
        if (p1_fire) {
            choose_side(0);
            return 0;
        }
        if (p2_fire) {
            choose_side(1);
            return 1;
        }
        return -1;
    }
    bool consume_pending_card(unsigned slot, uint8_t* out_uid, int& out_kind) noexcept {
        if (slot >= 2 || !card_pending[slot] || !card_latched)
            return false;
        if (out_uid)
            std::memcpy(out_uid, first_uid.data(), first_uid.size());
        out_kind = latched_kind;
        card_pending[slot] = false;
        card_latched = false;
        reader0_handoff = true;
        need_arm_handoff = true;
        return true;
    }
    bool reader_suppressed_for(unsigned slot) const noexcept {
        if (slot >= 2)
            return false;
        if (phase == LoginPhase::ClaimingSide)
            return true;
        if (phase == LoginPhase::Active)
            return int(slot) == first_owner && !card_pending[slot] && reader0_handoff;
        return false;
    }
    bool on_second_card_polled(const uint8_t* uid) noexcept {
        if (is_duplicate_uid(uid))
            return false;
        reader0_handoff = false;
        need_arm_handoff = false;
        return true;
    }
    bool controller_muted(int /*side*/) const noexcept { return phase == LoginPhase::ClaimingSide; }
    bool allow_solo_start(int side, uint8_t step0, uint8_t step1) const noexcept {
        if (phase != LoginPhase::Active || first_owner < 0 || side != first_owner)
            return false;
        const uint8_t first_stp = first_owner == 1 ? step1 : step0;
        const uint8_t sec_stp = second_owner() == 1 ? step1 : step0;
        return first_stp >= 15 && sec_stp <= 1;
    }
    bool p2_active_controls() const noexcept { return false; }
    bool should_skip_slot(int /*slot*/) const noexcept { return phase == LoginPhase::ClaimingSide; }
    bool should_hold_entry_abort() noexcept {
        if (phase == LoginPhase::ClaimingSide)
            return true;
        if (phase == LoginPhase::Active) {
            if (card_pending[0] || card_pending[1])
                return true;
            if (claim_grace_frames > 0) {
                --claim_grace_frames;
                return true;
            }
        }
        return false;
    }
    struct DispatchAction {
        bool started_second = false;
        bool stopped_handoff = false;
        int wake_slot = -1;
        int enable_reader0 = -1;
        bool timed_out_first = false;
    };
    DispatchAction sync_steps(uint8_t step0, uint8_t step1, int slot0_state, int slot1_state,
                              const uint8_t* slot0_uid = nullptr, const uint8_t* slot1_uid = nullptr) noexcept {
        DispatchAction act{};
        auto capture_uid = [&](int owner) {
            const int st = owner == 0 ? slot0_state : slot1_state;
            const uint8_t* uid = owner == 0 ? slot0_uid : slot1_uid;
            if (!first_had_card && st == 5 && uid) {
                first_had_card = true;
                std::memcpy(first_uid.data(), uid, first_uid.size());
            }
        };
        if (phase == LoginPhase::WaitingFirst) {
            if (step0 >= 2 || step1 >= 2) {
                first_owner = (step1 >= 2 && step0 < 2) ? 1 : 0;
                capture_uid(first_owner);
                phase = LoginPhase::Active;
            }
        }
        if (phase == LoginPhase::Active) {
            if (step0 >= 2 || step1 >= 2)
                claim_grace_frames = 0;
            if (first_owner < 0)
                first_owner = (step1 >= 2 && step0 < 2) ? 1 : 0;
            const int sec = second_owner();
            const uint8_t first_stp = first_owner == 1 ? step1 : step0;
            const uint8_t sec_stp = sec == 1 ? step1 : step0;
            const int sec_state = sec == 1 ? slot1_state : slot0_state;
            capture_uid(first_owner);

            if (first_stp >= 17 && sec_stp <= 1) {
                const bool was_handoff = reader0_handoff;
                reset();
                act.timed_out_first = true;
                if (was_handoff) {
                    act.stopped_handoff = true;
                    act.enable_reader0 = 0;
                }
                return act;
            }

            const bool card_consumed = !card_pending[size_t(first_owner)] && !card_latched;
            if (sec_stp >= 2 || sec_state == 5) {
                if (reader0_handoff) {
                    reader0_handoff = false;
                    need_arm_handoff = false;
                    act.stopped_handoff = true;
                    act.enable_reader0 = 0;
                } else {
                    need_arm_handoff = false;
                }
            } else if (card_consumed && (need_arm_handoff || (!reader0_handoff && first_stp >= 2))) {
                reader0_handoff = true;
                need_arm_handoff = false;
                act.started_second = true;
                act.wake_slot = (sec_state == 1) ? sec : -1;
                act.enable_reader0 = 1;
            }

            if (step0 >= 15 && step1 >= 15) {
                phase = LoginPhase::Done;
                if (reader0_handoff) {
                    reader0_handoff = false;
                    need_arm_handoff = false;
                    act.stopped_handoff = true;
                    act.enable_reader0 = 0;
                }
            }
        }
        return act;
    }
};
inline LoginCoordinator login;

struct DoublePurpleTracker {
    static constexpr double window_seconds = 0.40;
    bool prev_pink = false;
    bool armed = false;
    double first_press_at = 0.0;

    void reset() noexcept {
        prev_pink = armed = false;
        first_press_at = 0.0;
    }
    bool sample(unsigned raw_held, double now) noexcept {
        const bool pink = (raw_held & 0x10u) != 0;
        const bool edge = pink && !prev_pink;
        prev_pink = pink;
        if (!edge)
            return false;
        if (armed && (now - first_press_at) <= window_seconds) {
            armed = false;
            first_press_at = 0.0;
            return true;
        }
        armed = true;
        first_press_at = now;
        return false;
    }
};
inline DoublePurpleTracker double_purple;

struct OptionsInputIsolation {
    uint32_t p1_held, p1_presses, p1_cab_held, p1_cab_presses, p2_mask, p2_presses;
};
inline constexpr OptionsInputIsolation resolve_options_inputs(bool options_active, bool p2_owns_options,
                                                              uint32_t p1_held, uint32_t p1_presses,
                                                              uint32_t p1_cab_held, uint32_t p1_cab_presses,
                                                              uint32_t p2_mask, uint32_t p2_presses) noexcept {
    if (!options_active)
        return {p1_held, p1_presses, p1_cab_held, p1_cab_presses, p2_mask, p2_presses};
    if (p2_owns_options)
        return {p2_mask, p2_presses, 0u, 0u, p2_mask, p2_presses};
    return {p1_held, p1_presses, p1_cab_held, p1_cab_presses, 0u, 0u};
}

struct DiffInputState {
    int prev_mode = 0;
    int prev_touch_state = 0;
    bool debounce_frame = false;

    void reset() noexcept { *this = {}; }
    void begin_frame(int input_mode, int touch_state) noexcept {
        const bool entered = (input_mode == 3 && prev_mode != 3) ||
                             (input_mode == 3 && prev_touch_state > 0 && touch_state != prev_touch_state);
        debounce_frame = entered;
        prev_mode = input_mode;
        prev_touch_state = touch_state;
    }
    void end_frame(int input_mode_after) noexcept { prev_mode = input_mode_after; }
};
inline DiffInputState diff_state;

struct DiffInputFilterResult {
    uint32_t cab1, cab2, gtr1, gtr2;
};
inline constexpr DiffInputFilterResult filter_diff_inputs(int player_idx, bool debounce, uint32_t cab1, uint32_t cab2,
                                                            uint32_t p1_held, uint32_t gtr1, uint32_t p2_held,
                                                            uint32_t gtr2) noexcept {
    if (debounce)
        return {0u, 0u, 0u, 0u};
    if (player_idx == 0)
        return {(p1_held & 0x10u) ? (cab1 & ~0x1E0u) : cab1, 0u, (p1_held & 0x10u) ? (gtr1 & ~0x63u) : gtr1, 0u};
    if (player_idx == 1)
        return {0u, (p2_held & 0x10u) ? (cab2 & ~0x1E0u) : cab2, 0u, (p2_held & 0x10u) ? (gtr2 & ~0x63u) : gtr2};
    return {cab1, cab2, gtr1, gtr2};
}

struct DiffCellPair {
    RECT p1, p2;
};
inline constexpr DiffCellPair compute_diff_cell_rects(const RECT& cell, bool same_cell) noexcept {
    if (!same_cell)
        return {cell, cell};
    return {cell, RECT{cell.left + 6, cell.top + 6, cell.right - 6, cell.bottom - 6}};
}

inline constexpr bool should_force_dual_audio(bool two_player, uint32_t cab_inst, uint32_t mch, bool admitted_2p,
                                              bool both_active, bool in_preview, bool is_init_site) noexcept {
    return two_player && cab_inst == 1 && mch == 3 &&
           (is_init_site || (admitted_2p && both_active && !in_preview));
}

inline bool safe_scissor_node(const uint8_t* node) noexcept {
    if (!node)
        return false;
    return *reinterpret_cast<const void* const*>(node + target::layout::asset) != nullptr;
}

inline bool hud_ready = false, admitted = false, second_options = false, options_open = false;
inline int settings_owner = -1;
inline thread_local bool in_sprite_scissor_set = false, want_scissor_test = false;

inline void set_reader_ctrl(unsigned unit, bool enable) {
    const auto& p = target::get();
    if (!p.card_release_enabled || !p.card_read_ctrl_import || !p.card_device_error_import ||
        memory<int>(p.card_release_enabled) <= 0)
        return;
    const auto is_err = *reinterpret_cast<uint8_t(__fastcall* const*)(unsigned)>(at(p.card_device_error_import));
    const auto ctrl = *reinterpret_cast<int(__fastcall* const*)(unsigned, uint8_t)>(at(p.card_read_ctrl_import));
    if (is_err && ctrl && !is_err(unit))
        ctrl(unit, enable ? 1 : 0);
}
inline void stop_handoff(bool disable_reader0) {
    if (login.reader0_handoff) {
        login.reader0_handoff = false;
        if (disable_reader0)
            set_reader_ctrl(0, false);
    }
}
inline void reset_login_state(bool disable_reader0) {
    stop_handoff(disable_reader0);
    login.reset();
    entry_ui.reset();
}
inline void arm_handoff_if_needed() {
    if (!login.need_arm_handoff)
        return;
    login.need_arm_handoff = false;
    const auto& p = target::get();
    const int sec = login.second_owner();
    if (sec < 0)
        return;
    if (p.card_slots) {
        const auto slot_va = p.card_slots + size_t(sec) * p.card_slot_stride;
        const int st = memory<int>(slot_va + target::layout::card_slot_state);
        if (st == 5) {
            login.reader0_handoff = false;
            return;
        }
        if (st == 1 && p.card_start_read)
            reinterpret_cast<int(__fastcall*)(int)>(at(p.card_start_read))(sec);
    }
    set_reader_ctrl(0, true);
}
inline void apply_dispatch_action(const LoginCoordinator::DispatchAction& act, const target::Profile& p) {
    if (act.wake_slot >= 0 && p.card_start_read)
        reinterpret_cast<int(__fastcall*)(int)>(at(p.card_start_read))(act.wake_slot);
    if (act.enable_reader0 >= 0)
        set_reader_ctrl(0, act.enable_reader0 != 0);
}
inline constexpr auto p2_controls = [](bool settings = false) {
    return config.guitar_two_player && admitted && (settings ? second_options : login.p2_active_controls());
};
inline bool login_overlay_visible() {
    if (!config.guitar_two_player || !admitted)
        return false;
    const auto& p = target::get();
    if ((p.attract_state && memory<uint32_t>(p.attract_state) != 0) ||
        (p.selection_owner && memory<uintptr_t>(p.selection_owner) != 0))
        return false;
    if (login.phase == LoginPhase::ClaimingSide || login.phase == LoginPhase::Active)
        return true;
    if (login.phase == LoginPhase::Done) {
        if (!p.entry_owner)
            return false;
        const auto* owner = memory<const uint8_t*>(p.entry_owner);
        if (!owner)
            return false;
        if (p.entry_gate && memory<uint8_t>(p.entry_gate) == 0)
            return false;
        const int ephase = *reinterpret_cast<const int*>(owner + target::layout::login::phase);
        return ephase >= 5 && ephase <= 10;
    }
    return false;
}
inline constexpr auto input_tail = +[](InlineContext& c) {
    const auto& p = target::get();
    c.rsi += target::layout::guitar_input_stride, c.cmp32(uint32_t(c.rbp), 1);
    if (c.rbp != 1 || memory<uint32_t>(p.cabinet_instrument) != 1 || memory<uint32_t>(p.entry_machine) != 3)
        return;
    const auto att = memory<uint32_t>(p.attract_state);
    unsigned mask = 0;
    const bool bef = player.ready, title = att >= 0x16 && att <= 0x1c;
    if (title) {
        admitted = false;
        reset_login_state(false);
        double_purple.reset();
        diff_state.reset();
    }
    const unsigned prev_mask = player.previous_mask;
    player.sample(reader.load(), mask);
    (void)(bef != player.ready && (log("Guitar P2 SDK input %s", player.ready ? "ready" : "unavailable"), 1));
    unsigned raw_mask = (admitted && !title && player.ready) ? mask : 0u;
    const unsigned raw_presses = (admitted && !title && player.ready) ? (raw_mask & ~prev_mask) : 0u;
    player.previous_mask = (admitted && !title && player.ready) ? raw_mask : 0u;
    mask = raw_mask;
    const unsigned p2_presses = raw_presses;

    const bool on_entry = admitted && !title && (!p.selection_owner || memory<uintptr_t>(p.selection_owner) == 0);
    if (on_entry && p.p1_instrument_input) {
        const unsigned p1_raw = memory<unsigned>(p.p1_instrument_input);
        const bool p1_start =
            p.p1_cabinet_input
                ? (((memory<unsigned>(p.p1_cabinet_input - 12) | memory<unsigned>(p.p1_cabinet_input)) & 4u) != 0)
                : false;
        const bool p2_start = player.ready && (((player.previous & 0x80u) != 0) || player.start_pressed);
        const int claimed = login.on_claim_inputs(p1_raw, player.ready ? player.previous : 0u, p1_start, p2_start);
        if (claimed >= 0) {
            log("Guitar 2P card claimed for P%d", claimed + 1);
            if (p.card_slots) {
                const auto slot_va = p.card_slots + size_t(claimed) * p.card_slot_stride;
                if (memory<int>(slot_va + target::layout::card_slot_state) == 1 && p.card_start_read)
                    reinterpret_cast<int(__fastcall*)(int)>(at(p.card_start_read))(claimed);
                if (memory<int>(slot_va + target::layout::card_slot_state) != 4)
                    memory<int>(slot_va + target::layout::card_slot_state) = 4;
            }
            if (p.p1_instrument_input)
                memory<unsigned>(p.p1_instrument_input) = 0;
            if (p.p1_guitar_presses)
                memory<unsigned>(p.p1_guitar_presses) = 0;
            if (p.p1_cabinet_input) {
                memory<unsigned>(p.p1_cabinet_input) = 0;
                memory<unsigned>(p.p1_cabinet_input - 12) = 0;
            }
            mask = 0;
            entry_ui.prev_held = {};
            entry_ui.prev_start = {};
            entry_ui.repeat_at = {};
        } else {
            arm_handoff_if_needed();
            const uint8_t* owner = p.entry_owner ? memory<const uint8_t*>(p.entry_owner) : nullptr;
            if (login.phase == LoginPhase::Active && owner && p.entry_step_p1) {
                namespace LL = target::layout::login;
                const uint8_t disp0 = owner[LL::dispatcher];
                const uint8_t disp1 = owner[LL::player_stride + LL::dispatcher];
                const double now = seconds();
                auto zero_slot_inputs = [&](int s) {
                    if (s == 0) {
                        memory<unsigned>(p.p1_instrument_input) = 0;
                        if (p.p1_guitar_presses)
                            memory<unsigned>(p.p1_guitar_presses) = 0;
                        if (p.p1_cabinet_input) {
                            memory<unsigned>(p.p1_cabinet_input) = 0;
                            memory<unsigned>(p.p1_cabinet_input - 12) = 0;
                        }
                    } else {
                        mask = 0;
                    }
                };
                for (int slot = 0; slot < 2; ++slot) {
                    const uint8_t* pl = owner + size_t(slot) * LL::player_stride;
                    const uint8_t disp = pl[LL::dispatcher];
                    const int pin_st = p.pin_step ? memory<int>(p.pin_step + size_t(slot) * LL::pin_stride) : 0;
                    const int reg_st = p.registration_step
                                           ? memory<int>(p.registration_step + size_t(slot) * LL::registration_stride)
                                           : 0;
                    const int pay_st = memory<int>(p.entry_step_p1 + size_t(slot) * LL::payment_stride);
                    const uint8_t* plan_ui = pl + LL::plan;
                    const int plan_st = *reinterpret_cast<const int*>(plan_ui + LL::plan_step);
                    const unsigned held = (slot == 0) ? p1_raw : (player.ready ? player.previous : 0u);
                    const bool start = (slot == 0) ? p1_start : p2_start;
                    const unsigned edge = held & ~entry_ui.prev_held[slot];
                    const bool start_edge = start && !entry_ui.prev_start[slot];
                    entry_ui.prev_held[slot] = held;
                    entry_ui.prev_start[slot] = start;

                    constexpr unsigned nav_bits = 0x01u | 0x02u | 0x20u | 0x40u;
                    if ((held & nav_bits) == 0)
                        entry_ui.repeat_at[slot] = 0.0;
                    const bool nav_fire =
                        (edge & nav_bits) != 0 || ((held & nav_bits) != 0 && now >= entry_ui.repeat_at[slot]);
                    if (nav_fire)
                        entry_ui.repeat_at[slot] = now + ((edge & nav_bits) ? 0.28 : 0.12);
                    const unsigned dir_src = (edge & nav_bits) ? edge : held;

                    if ((disp == 8 && pin_st == 1) || (disp == 7 && (reg_st == 1 || reg_st == 3))) {
                        if (nav_fire) {
                            const int dx = !!((dir_src & 0x40u)) - !!((dir_src & 0x20u));
                            const int dy = !!((dir_src & 0x02u)) - !!((dir_src & 0x01u));
                            entry_ui.pin_cursor[slot] = step_pin_cursor(entry_ui.pin_cursor[slot], dx, dy);
                        }
                        if ((edge & 0x10u) != 0)
                            entry_ui.push_keypad(unsigned(slot), pin_grid_keycode(entry_ui.pin_cursor[slot]));
                        else if (start_edge && entry_ui.pin_cursor[slot] == 9)
                            entry_ui.push_keypad(unsigned(slot), pin_grid_keycode(9));
                        zero_slot_inputs(slot);
                    } else if (disp == 14 && pay_st == 18 && (plan_st == 7 || plan_st == 8)) {
                        const auto* ids = reinterpret_cast<const int*>(plan_ui + LL::plan_option_ids);
                        int indices[6];
                        const int opt_count =
                            plan_rows(ids, *reinterpret_cast<const int*>(plan_ui + LL::plan_option_count), indices);
                        if (opt_count > 0) {
                            if (nav_fire) {
                                const int dy =
                                    !!((dir_src & (0x02u | 0x40u))) - !!((dir_src & (0x01u | 0x20u)));
                                entry_ui.plan_cursor[slot] = step_plan_cursor(entry_ui.plan_cursor[slot], dy, opt_count);
                                entry_ui.plan_commit_pending[slot] = -1;
                            }
                            entry_ui.plan_cursor[slot] = std::clamp(entry_ui.plan_cursor[slot], 0, opt_count - 1);
                            const int native_index = indices[entry_ui.plan_cursor[slot]];
                            *reinterpret_cast<int*>(const_cast<uint8_t*>(plan_ui) + LL::plan_cursor) = native_index;
                            const int cur_opt_id = ids[native_index];
                            const bool checked_in = plan_ui[LL::checked_in] != 0;
                            const bool multi = plan_ui[LL::plan_multiplayer] != 0;
                            const int coin_light = *reinterpret_cast<const int*>(plan_ui + LL::plan_coin_light);
                            const int coin_std = *reinterpret_cast<const int*>(plan_ui + LL::plan_coin_std);
                            const int coin_pf10 = *reinterpret_cast<const int*>(plan_ui + LL::plan_coin_pf10);
                            const int coin_pf15 = *reinterpret_cast<const int*>(plan_ui + LL::plan_coin_pf15);
                            if (((edge & 0x10u) != 0 || start_edge) &&
                                plan_option_enabled(cur_opt_id, checked_in, multi, coin_light, coin_std, coin_pf10,
                                                    coin_pf15))
                                entry_ui.plan_commit_pending[slot] = native_index;
                        }
                        zero_slot_inputs(slot);
                    } else if (disp <= 1) {
                        if (slot == 1 && login.second_owner() == 1 && login.reader0_handoff && player.start_pressed)
                            mask |= 0x90u;
                    } else if (disp == 15) {
                        (void)login.allow_solo_start(slot, disp0, disp1);
                    }
                }
            } else if (login.phase == LoginPhase::Active && login.second_owner() == 1 && login.reader0_handoff &&
                       player.start_pressed) {
                mask |= 0x90u;
            }
            if (login.controller_muted(0)) {
                memory<unsigned>(p.p1_instrument_input) = 0;
                if (p.p1_guitar_presses)
                    memory<unsigned>(p.p1_guitar_presses) = 0;
                if (p.p1_cabinet_input) {
                    memory<unsigned>(p.p1_cabinet_input) = 0;
                    memory<unsigned>(p.p1_cabinet_input - 12) = 0;
                }
            }
            if (login.controller_muted(1))
                mask = 0u;
        }
    }

    bool song_menu_ready = false;
    if (admitted && !title && player.ready && p.selection_owner) {
        const auto* owner = memory<const uint8_t*>(p.selection_owner);
        if (owner) {
            const int stg = *reinterpret_cast<const int*>(owner + target::layout::selection::stage);
            const int md = *reinterpret_cast<const int*>(owner + target::layout::selection::input_mode);
            const unsigned p2a = *reinterpret_cast<const unsigned*>(owner + target::layout::selection::p2_active);
            song_menu_ready = (stg == 7 && md == 2 && p2a != 0);
        }
    }
    if (song_menu_ready && p.guitar_gesture_p2) {
        if (double_purple.sample(player.previous, seconds()) && !options_open)
            memory<uint8_t>(p.guitar_gesture_p2) = 1;
    } else
        double_purple.reset();

    if (admitted && options_open) {
        auto& p1_h = memory<unsigned>(p.p1_instrument_input);
        unsigned zero_presses = 0, zero_cab_held = 0, zero_cab_pr = 0;
        auto& p1_pr = p.p1_guitar_presses
                          ? memory<unsigned>(p.p1_guitar_presses)
                          : (p.p1_instrument_input ? memory<unsigned>(p.p1_instrument_input +
                                                                      target::layout::navigation::instrument_presses)
                                                   : zero_presses);
        auto& p1_ch = p.p1_cabinet_input ? memory<unsigned>(p.p1_cabinet_input - 12) : zero_cab_held;
        auto& p1_cp = p.p1_cabinet_input ? memory<unsigned>(p.p1_cabinet_input) : zero_cab_pr;
        const auto iso = resolve_options_inputs(options_open, second_options, p1_h, p1_pr, p1_ch, p1_cp, mask, p2_presses);
        p1_h = iso.p1_held;
        p1_pr = iso.p1_presses;
        if (p.p1_cabinet_input) {
            p1_ch = iso.p1_cab_held;
            p1_cp = iso.p1_cab_presses;
        }
        mask = iso.p2_mask;
        if (second_options && p.guitar_gesture_p1)
            memory<uint8_t>(p.guitar_gesture_p1) = 0;
        if (!second_options && p.guitar_gesture_p2)
            memory<uint8_t>(p.guitar_gesture_p2) = 0;
    }

    const bool p2_tilt_active =
        admitted && !title && player.ready && (!on_entry || !login.controller_muted(1)) &&
        (!options_open || second_options);
    const auto t = p2_tilt_active ? player.tilt(axes.load()) : std::array<int, 3>{-3023, 0, 0};
    for (unsigned i = 0; i < 3; ++i)
        memory<int>(p.guitar_p2_tilt + i * 4) = t[i];
    if (p2_tilt_active)
        mask |= t[1] / 50 < -34 ? 0x8000 : 0;
    (void)((mask & 0x80) && (*reinterpret_cast<unsigned*>(c.rsi) |= 0x80));
    c.rdi = mask, c.r14 = 0, c.ip = reinterpret_cast<uintptr_t>(at(p.guitar_input_fold));
};
struct OptionEditor {
    using Block = std::array<uint8_t, target::layout::guitar_option_bytes>;
    Block original{};
    bool editing = false;
    void begin(Block& one, const Block& two) {
        (void)(!editing && (original = one, one = two, editing = true));
    }
    void finish(Block& one, Block& two, bool commit) {
        (void)(editing && (two = commit ? one : two, one = original, !(editing = false)));
    }
};
inline OptionEditor editor;
inline constexpr auto end_options = [](bool commit) {
    const auto& p = target::get();
    const auto a = p.guitar_options;
    if (a)
        editor.finish(memory<OptionEditor::Block>(a),
                      memory<OptionEditor::Block>(a + target::layout::guitar_options_stride), commit);
    if (options_open && p.guitar_gesture_p2)
        memory<uint8_t>(p.guitar_gesture_p2) = 0;
    options_open = second_options = false;
    settings_owner = -1;
};
inline constexpr auto open_options = +[](InlineContext& c) {
    c.rdx = 8;
    const auto& p = target::get();
    if (admitted && !options_open && c.rbp == 1 && c.rdi && memory<uintptr_t>(p.selection_owner) == c.rdi &&
        *reinterpret_cast<unsigned*>(c.rdi + target::layout::selection::p2_active)) {
        second_options = true;
        settings_owner = 1;
        editor.begin(memory<OptionEditor::Block>(p.guitar_options),
                     memory<OptionEditor::Block>(p.guitar_options + target::layout::guitar_options_stride));
    }
};
inline int (*native_menu)();
inline int song_menu() {
    using namespace target::layout;
    const auto& p = target::get();
    auto* owner = memory<uint8_t*>(p.selection_owner);
    auto st = [&] {
        if (!owner || memory<uint8_t*>(p.selection_owner) != owner ||
            *reinterpret_cast<int*>(owner + selection::stage) != 7 ||
            *reinterpret_cast<int*>(owner + selection::input_mode) != 2)
            return 0;
        auto* ctrl = *reinterpret_cast<uint8_t**>(owner + target::layout::navigation::touch_controller);
        return ctrl ? *reinterpret_cast<int*>(ctrl + target::layout::navigation::touch_state) : 0;
    };
    reset_login_state(false);
    const int bef = admitted && owner && *reinterpret_cast<unsigned*>(owner + selection::p2_active) ? st() : 0;
    if (bef < 1 || bef > 10)
        return end_options(true), native_menu();
    (void)(bef != 10 && (end_options(true), 1));
    const int res = native_menu(), aft = st();
    if (aft == 10 && bef != 10) {
        options_open = true;
        settings_owner = second_options ? 1 : 0;
        log("Guitar settings opened for P%u", second_options ? 2u : 1u);
    }
    return (void)(aft != 10 && (end_options(bef == 10), 1)), res;
}
inline constexpr auto card_read = +[](InlineContext& c) {
    const auto& p = target::get();
    auto poll = reinterpret_cast<int(__fastcall*)(unsigned, uint8_t*, int*)>(at(p.card_poll_hardware));
    const auto slot = unsigned(c.rcx);
    auto* uid = reinterpret_cast<uint8_t*>(c.rdx);
    auto* kind = reinterpret_cast<int*>(c.r8);
    if (!admitted || (p.attract_state && memory<uint32_t>(p.attract_state) != 0)) {
        c.rax = unsigned(poll(slot, uid, kind));
        return;
    }
    if (login.consume_pending_card(slot, uid, *kind)) {
        log("Guitar 2P delivering claimed card to slot %u", slot);
        arm_handoff_if_needed();
        c.rax = 0;
        return;
    }
    if (login.reader_suppressed_for(slot)) {
        std::memset(uid, 0, target::layout::card_slot_uid_bytes);
        *kind = 0;
        c.rax = 1;
        return;
    }
    int res = poll(slot, uid, kind);
    if (login.phase == LoginPhase::WaitingFirst) {
        if (res == 0) {
            login.latch_first_card(uid, *kind);
            log("Guitar 2P card #1 latched from reader %u; waiting for side claim", slot);
            std::memset(uid, 0, target::layout::card_slot_uid_bytes);
            *kind = 0;
            res = 1;
        }
        c.rax = unsigned(res);
        return;
    }
    if (login.phase == LoginPhase::Active && int(slot) == login.second_owner() && login.reader0_handoff) {
        if (res != 0 && slot == 1)
            res = poll(0, uid, kind);
        if (res == 0) {
            if (!login.on_second_card_polled(uid)) {
                std::memset(uid, 0, target::layout::card_slot_uid_bytes);
                *kind = 0;
                res = 1;
            } else {
                set_reader_ctrl(0, false);
                log("Guitar P%d card #2 accepted for slot %u", login.second_owner() + 1, slot);
            }
        }
    }
    c.rax = unsigned(res);
};
inline constexpr auto login_dispatch = +[](InlineContext& c) {
    const unsigned stp = *reinterpret_cast<uint8_t*>(c.r14);
    c.rax = stp * 3;
    const int slot = int(c.rbx);
    if (!admitted || (slot != 0 && slot != 1))
        return;
    const auto& p = target::get();
    const auto* base0 = reinterpret_cast<const uint8_t*>(c.r14 - size_t(slot) * target::layout::login::player_stride);
    const uint8_t stp0 = *base0;
    const uint8_t stp1 = *(base0 + target::layout::login::player_stride);
    const int s0_state = p.card_slots ? memory<int>(p.card_slots) : 0;
    const int s1_state = p.card_slots ? memory<int>(p.card_slots + p.card_slot_stride) : 0;
    const uint8_t* s0_uid = p.card_slots ? static_cast<const uint8_t*>(at(p.card_slots + target::layout::card_slot_uid)) : nullptr;
    const uint8_t* s1_uid = p.card_slots ? static_cast<const uint8_t*>(at(p.card_slots + p.card_slot_stride + target::layout::card_slot_uid)) : nullptr;
    const auto act = login.sync_steps(stp0, stp1, s0_state, s1_state, s0_uid, s1_uid);
    apply_dispatch_action(act, p);
    if (act.started_second) {
        log("Guitar P%d active; P%d shared reader 0 handoff armed", login.first_owner + 1,
            login.second_owner() + 1);
    } else if (act.timed_out_first) {
        log("Guitar first player login ended/timed out; returning to WaitingFirst");
    }
    if (login.should_skip_slot(slot))
        c.ip = reinterpret_cast<uintptr_t>(at(p.guitar_login_next));
};
inline constexpr auto initial_option = +[](InlineContext& c) {
    const auto& p = target::get();
    const auto set = reinterpret_cast<void (*)(int, int, int)>(at(p.guitar_option_set));
    set(int(c.rcx), int(c.rdx), int(c.r8));
    (void)(admitted && c.rcx == 0 && memory<uint32_t>(p.cabinet_instrument) == 1 &&
           memory<uint32_t>(p.entry_machine) == 3 &&
           (set(1, int(c.rdx), int(c.r8)),
            log("Guitar P2 shared initial option %u = %u", unsigned(c.rdx), unsigned(c.r8)), 1));
};
inline constexpr auto card_readers = +[](InlineContext& c) {
    const auto mdl = *reinterpret_cast<const uint32_t*>(c.rcx + 0x10);
    const bool dual = mdl == 0x4000 && memory<uint32_t>(target::get().entry_instrument_source) == 1;
    c.cmp32(dual ? 0 : mdl, 0x4000), (void)(dual && (log("Guitar P2 initializing two native card reader slots"), 1));
};
inline constexpr auto entry_store = +[](InlineContext& c) {
    end_options(false);
    diff_state.reset();
    const auto& p = target::get();
    auto& sng = memory<uint8_t>(p.entry_single_flag);
    const auto mch = memory<uint32_t>(p.entry_machine);
    const auto inst = memory<uint8_t>(p.entry_session + target::layout::entry_instrument);
    const bool exp = config.guitar_two_player && hud_ready && mch == 3 && inst == 1 && sng == 0 && c.rcx == 1 &&
                     c.rax == reinterpret_cast<uintptr_t>(at(p.entry_session));
    admitted = exp, reset_login_state(false), sng = uint8_t(c.rcx = exp ? 0 : c.rcx);
    if (exp && p.card_slots) {
        for (int slot = 0; slot < 2; ++slot) {
            const auto slot_va = p.card_slots + size_t(slot) * p.card_slot_stride;
            if (memory<int>(slot_va + target::layout::card_slot_state) == 5 &&
                (memory<int>(slot_va + target::layout::card_slot_result) > 0 ||
                 memory<int>(slot_va + target::layout::card_slot_valid) > 0)) {
                login.latch_first_card(static_cast<const uint8_t*>(at(slot_va + target::layout::card_slot_uid)),
                                       memory<int>(slot_va + target::layout::card_slot_kind));
                memory<int>(slot_va + target::layout::card_slot_result) = 0;
                memory<int>(slot_va + target::layout::card_slot_valid) = 0;
                memory<uint8_t>(slot_va + target::layout::card_slot_edge) = 0;
                memory<int>(slot_va + target::layout::card_slot_kind) = 0;
                std::memset(at(slot_va + target::layout::card_slot_uid), 0, target::layout::card_slot_uid_bytes);
                memory<int>(slot_va + target::layout::card_slot_state) = 4;
                log("Guitar 2P captured card from title/entry slot %d; entering ClaimingSide", slot);
                break;
            }
        }
    }
    log("Experimental Guitar 2P: machine %u, instrument %u, single flag %u, expanded %u", mch, unsigned(inst),
        unsigned(sng), unsigned(exp));
};
inline constexpr auto layout_init = +[](InlineContext& c) {
    end_options(true);
    auto* st = reinterpret_cast<uint8_t*>(c.r9);
    st[target::layout::play_reset] = 0;
    auto* lay = st + target::layout::play_layout;
    const auto& p = target::get();
    (void)(lay == at(p.guitar_layout) && *lay == 1 && lay[target::layout::guitar_p2_from_layout] &&
           memory<uint32_t>(p.entry_machine) == 3 && memory<uint32_t>(p.cabinet_instrument) == 1 &&
           (*lay = 0, log("Experimental Guitar 2P: P2 active, selecting native split gameplay layout"), 1));
};
template <bool front> inline void lane_pass(InlineContext& c) {
    const auto& p = target::get();
    const auto mch = *reinterpret_cast<const uint32_t*>(reinterpret_cast<const uint8_t*>(front ? c.rdx : c.rcx) + 0x10);
    const bool sp = mch == 0x4000 && memory<uint32_t>(p.cabinet_instrument) == 1 && !memory<uint8_t>(p.guitar_layout) &&
                    memory<uint8_t>(p.guitar_layout + target::layout::guitar_p2_from_layout);
    c.cmp32(sp ? 0 : mch, 0x4000);
}
inline constexpr auto common_load = +[](InlineContext& c) {
    const auto& p = target::get();
    auto ld = reinterpret_cast<int (*)(int, const char*)>(at(p.guitar_register));
    c.rax = unsigned(ld(int(c.rcx), reinterpret_cast<const char*>(c.rdx)));
    if (memory<uint32_t>(p.cabinet_instrument) == 1) {
        const auto sl = ld(int(c.rcx), "game_common_10");
        hud_ready = sl >= 0 && sl < 128 && c.rax < 128;
        log("Guitar P2 HUD slot %d (live %u), ready %u", sl, unsigned(c.rax), unsigned(hud_ready));
    }
};
inline constexpr auto hud_init = +[](InlineContext& c) {
    const auto& p = target::get();
    *reinterpret_cast<uint64_t*>(c.native_rsp() + 0x50) = c.rdi;
    (void)(memory<uint32_t>(p.entry_machine) == 3 && memory<uint32_t>(p.cabinet_instrument) == 1 &&
           !memory<uint8_t>(p.guitar_layout) &&
           memory<uint8_t>(p.guitar_layout + target::layout::guitar_p2_from_layout) && (c.cmp32(0, 3), 1));
};
inline constexpr auto skin_init = +[](InlineContext& c) {
    using namespace target::layout;
    auto* st = reinterpret_cast<uint8_t*>(c.rax);
    st[guitar_skin] = 0;
    (void)(st[play_layout + guitar_p2_from_layout] && !st[play_layout] &&
           memory<unsigned>(target::get().cabinet_instrument) == 1 &&
           (log("Guitar P2 skin %u, using ARENA default", unsigned(st[guitar_skin + guitar_skin_stride])),
            st[guitar_skin + guitar_skin_stride] = 0, st[guitar_shutter_skin] = 98,
            st[guitar_shutter_skin + guitar_skin_stride] = 98, 1));
};
inline constexpr auto split_result = [] {
    const auto& p = target::get();
    return config.guitar_two_player && memory<unsigned>(p.cabinet_instrument) == 1 &&
           memory<unsigned>(p.entry_machine) == 3 && !memory<uint8_t>(p.guitar_layout) &&
           memory<uint8_t>(p.player_active) && memory<uint8_t>(p.player_active + 1);
};
inline constexpr auto result_asset = +[](InlineContext& c) {
    const auto& p = target::get();
    c.rcx = reinterpret_cast<uintptr_t>(at(split_result() ? p.guitar_result_common : p.guitar_result_live));
};
inline constexpr auto result_version =
    +[](InlineContext& c) { c.cmp32(split_result() ? 0 : *reinterpret_cast<const uint32_t*>(c.rcx + 0x10), 0x4000); };
inline constexpr auto result_skill_color = +[](void* parent, const char* name) -> void* {
    const auto& p = target::get();
    auto* node = reinterpret_cast<void* (*)(void*, const char*)>(at(p.result_find_child))(parent, name);
    return (void)(node && (reinterpret_cast<void (*)(void*, const char*)>(at(p.result_set_texture))(
                               node, "gdg_live_nr_skl_cl_00.png"),
                           1)),
           node;
};
inline void adjust_skill_disc(void* parent, void* (*find)(void*, const char*)) {
    using namespace target::layout;
    const auto& p = target::get();
    auto link = [](void* n, size_t off) { return *reinterpret_cast<void**>(static_cast<uint8_t*>(n) + off); };
    std::array<void*, 4> layers{};
    auto* node = find(parent, "gdg_nr_t_skl02.png");
    for (size_t i = 0; i < 4; ++i) {
        auto* lay = (node && find(node, "gdg_nr_t_skl02.png") == node) ? link(node, track) : nullptr;
        if (!lay || bool(link(lay, track_rotation)) != (i != 0))
            return;
        layers[i] = node, node = link(node, sibling);
    }
    constexpr float zoom = 1.28f / 0.67f, shift = (0.5f - 0.005682f) * 266.f * zoom;
    reinterpret_cast<void (*)(void*, float, float)>(at(p.result_set_scale))(layers[0], zoom, zoom);
    reinterpret_cast<void (*)(void*, float, float, float)>(at(p.result_set_offset))(layers[0], -shift, shift, 0.f);
    for (size_t i = 1; i < 4; ++i)
        reinterpret_cast<void (*)(void*, bool)>(at(p.result_set_visible))(layers[i], false);
}
inline constexpr auto result_skill_digit = +[](void* parent, const char* name) -> void* {
    auto find = reinterpret_cast<void* (*)(void*, const char*)>(at(target::get().result_find_child));
    return adjust_skill_disc(parent, find), find(parent, name);
};
inline constexpr auto result_lookup = +[](InlineContext& c) {
    c.ip = reinterpret_cast<uintptr_t>(at(target::get().result_find_child));
    if (!c.rdx || !split_result())
        return;
    static constexpr const char* names[]{
        "gdg_live_nr_hantei00.png",  "gdg_nr_hantei00.png",  "gdg_live_nr_cmd00.png",  "gdg_nr_cmd00.png",
        "gdg_live_nr_cmd10.png",     "gdg_nr_cmd10.png",     "gdg_live_nr_cmd20.png",  "gdg_nr_cmd20.png",
        "gdg_live_nr_cmd30.png",     "gdg_nr_cmd30.png",     "gdg_live_nr_cmd40.png",  "gdg_nr_cmd40.png",
        "gdg_live_info_stage00.png", "gdg_info_stage00.png", "gdg_live_nr_backwh.png", "gdg_nr_backwh.png"};
    const std::string_view n(reinterpret_cast<const char*>(c.rdx));
    if (n == "rs00-com_num01c_00.png")
        c.ip = reinterpret_cast<uintptr_t>(result_skill_digit);
    else if (n == "00-gdg_live_nr_skl_cl_00.png")
        c.rdx = reinterpret_cast<uintptr_t>("00-gdg_nr_skl_cl_00.png"),
        c.ip = reinterpret_cast<uintptr_t>(result_skill_color);
    else
        for (size_t i = 0; i < std::size(names); i += 2)
            if (n == names[i])
                return (void)(c.rdx = reinterpret_cast<uintptr_t>(names[i + 1]));
};
inline constexpr auto system_mix = +[](InlineContext& c) {
    const auto& p = target::get();
    (void)(c.rsi == 2 && c.rdi == 8 && c.rbx >= 6011 && c.rbx <= 6013 && memory<uint32_t>(p.cabinet_instrument) == 1 &&
           memory<uint32_t>(p.entry_machine) == 3 && (c.rdi = 9));
    memory<uint32_t>(p.guitar_mix) = uint32_t(c.rdi);
};
inline intptr_t(__fastcall* native_guitar_diff_input)(int);
inline intptr_t __fastcall guitar_diff_input_hook(int player_idx) {
    const auto& p = target::get();
    if (!config.guitar_two_player || !admitted || (player_idx != 0 && player_idx != 1) || !p.selection_owner)
        return native_guitar_diff_input(player_idx);
    const auto* owner = memory<const uint8_t*>(p.selection_owner);
    if (!owner || !*reinterpret_cast<const unsigned*>(owner + target::layout::selection::p2_active))
        return native_guitar_diff_input(player_idx);

    auto& cab1 = memory<uint32_t>(p.p1_cabinet_input);
    auto& cab2 = memory<uint32_t>(p.p2_cabinet_input);
    auto& gtr1 = memory<uint32_t>(p.p1_guitar_presses);
    auto& gtr2 = memory<uint32_t>(p.p2_guitar_presses);
    const uint32_t p1_held = memory<uint32_t>(p.p1_instrument_input);
    const uint32_t p2_held = memory<uint32_t>(p.p2_guitar_held);

    const uint32_t orig_cab1 = cab1, orig_cab2 = cab2, orig_gtr1 = gtr1, orig_gtr2 = gtr2;
    const auto f = filter_diff_inputs(player_idx, diff_state.debounce_frame, orig_cab1, orig_cab2, p1_held, orig_gtr1,
                                      p2_held, orig_gtr2);
    cab1 = f.cab1;
    cab2 = f.cab2;
    gtr1 = f.gtr1;
    gtr2 = f.gtr2;
    const intptr_t res = native_guitar_diff_input(player_idx);
    cab1 = orig_cab1;
    cab2 = orig_cab2;
    gtr1 = orig_gtr1;
    gtr2 = orig_gtr2;
    return res;
}

inline intptr_t(__fastcall* native_song_select_update)();
inline intptr_t __fastcall song_select_update_hook() {
    const auto& p = target::get();
    const auto* owner = p.selection_owner ? memory<const uint8_t*>(p.selection_owner) : nullptr;
    int mode = 0, touch_st = 0;
    if (owner) {
        mode = *reinterpret_cast<const int*>(owner + target::layout::selection::input_mode);
        const auto* ctrl =
            *reinterpret_cast<const uint8_t* const*>(owner + target::layout::navigation::touch_controller);
        if (ctrl)
            touch_st = *reinterpret_cast<const int*>(ctrl + target::layout::navigation::touch_state);
    }
    diff_state.begin_frame(mode, touch_st);
    const intptr_t res = native_song_select_update();
    const auto* owner_after = p.selection_owner ? memory<const uint8_t*>(p.selection_owner) : nullptr;
    diff_state.end_frame(owner_after ? *reinterpret_cast<const int*>(owner_after + target::layout::selection::input_mode)
                                     : 0);
    return res;
}

inline constexpr bool diff_grid_active(int stage, int mode, bool p2) noexcept {
    return stage == 9 && mode == 3 && p2;
}

// Native 1920x1080 guitar/bass difficulty grid; Main::pixels scales to real resolution.
inline constexpr RECT diff_cell(int part, int level) noexcept {
    const int col = part == 1 ? 1 : 0;
    const int row = std::clamp(level, 0, 3);
    constexpr LONG left[]{1145, 1425};
    constexpr LONG right[]{1397, 1677};
    constexpr LONG top[]{766, 566, 366, 166};
    constexpr LONG height = 164;
    return RECT{left[col], top[row], right[col], top[row] + height};
}

inline bool diff_grid_visible() {
    if (!config.guitar_two_player || !admitted || options_open)
        return false;
    const auto& p = target::get();
    if (!p.selection_owner || !p.cabinet_instrument || memory<uint32_t>(p.cabinet_instrument) != 1)
        return false;
    const auto* owner = memory<const uint8_t*>(p.selection_owner);
    if (!owner)
        return false;
    return diff_grid_active(*reinterpret_cast<const int*>(owner + target::layout::selection::stage),
                            *reinterpret_cast<const int*>(owner + target::layout::selection::input_mode),
                            *reinterpret_cast<const unsigned*>(owner + target::layout::selection::p2_active) != 0);
}

struct DiffGridSnapshot {
    bool visible = false;
    int p1_diff = 0, p1_part = 0, p2_diff = 0, p2_part = 0;
    bool p1_confirmed = false, p2_confirmed = false;
    std::array<std::array<RECT, 4>, 2> cells{};
};

inline DiffGridSnapshot query_diff_grid() {
    DiffGridSnapshot snap{};
    if (!diff_grid_visible())
        return snap;
    const auto& p = target::get();
    const auto* owner = memory<const uint8_t*>(p.selection_owner);
    if (!owner || !p.chart_level)
        return snap;
    for (int part = 0; part < 2; ++part)
        for (int d = 0; d < 4; ++d)
            snap.cells[part][d] = diff_cell(part, d);
    snap.p1_diff = std::clamp(memory<int>(p.chart_level), 0, 3);
    snap.p1_part = std::clamp(memory<int>(p.chart_level + 4), 0, 1);
    snap.p2_diff = std::clamp(memory<int>(p.chart_level + target::layout::chart_player_stride), 0, 3);
    snap.p2_part = std::clamp(memory<int>(p.chart_level + target::layout::chart_player_stride + 4), 0, 1);
    if (p.chart_confirmed) {
        snap.p1_confirmed = memory<uint32_t>(p.chart_confirmed) != 0;
        snap.p2_confirmed = memory<uint32_t>(p.chart_confirmed + 4) != 0;
    }
    snap.visible = true;
    return snap;
}

inline thread_local void* gauge_clips[2][2]{};

inline void separate_split_combos(const target::Profile& p) {
    if (!p.guitar_combo_players || !p.result_set_offset)
        return;
    auto* first = memory<uint8_t*>(p.guitar_combo_players + 8);
    auto* second = memory<uint8_t*>(p.guitar_combo_players + 144 + 8);
    if (!safe_scissor_node(first) || !safe_scissor_node(second) || first == second)
        return;
    // Delta gives both split combo tracks the same right-side anchor.
    // Move only the duplicate P1 anchor and preserve native digit animation.
    if (*reinterpret_cast<const float*>(first) == 1696.5f && *reinterpret_cast<const float*>(second) == 1696.5f)
        reinterpret_cast<void (*)(void*, float, float, float)>(at(p.result_set_offset))(first, -1560.f, 0.f, 0.f);
}

inline void hud_clip_fix(bool playing = true) {
    for (size_t i = 0; i < 2; ++i)
        for (size_t j = 0; j < 2; ++j)
            gauge_clips[i][j] = nullptr;
    if (!playing || !config.guitar_two_player || !admitted)
        return;
    const auto& p = target::get();
    if (!p.hud_root || !p.hud_gauge_state || !p.cabinet_instrument || !p.result_find_child ||
        memory<uintptr_t>(p.hud_root) == 0 || memory<uint32_t>(p.cabinet_instrument) != 1 ||
        memory<uint8_t>(p.guitar_layout) != 0 ||
        memory<uint8_t>(p.guitar_layout + target::layout::guitar_p2_from_layout) == 0)
        return;
    separate_split_combos(p);
    // Guitar stores the gauge parent at +0xD0. Its fill and sparks are siblings.
    auto find = reinterpret_cast<uint8_t* (*)(uint8_t*, const char*)>(at(p.result_find_child));
    static constexpr const char* names[]{"gdg_gauge_gfm_label", "gdg_gauge_effgf01"};
    for (size_t i = 0; i < 2; ++i) {
        const auto base = p.hud_gauge_state + i * 0x1B0u;
        auto* gauge = memory<uint8_t*>(base + 0xD0u);
        if (!safe_scissor_node(gauge))
            continue;
        for (size_t j = 0; j < 2; ++j) {
            auto* node = find(gauge, names[j]);
            if (!safe_scissor_node(node))
                continue;
            if (j == 0 && !memory<uint8_t*>(base + 224) && !memory<uint8_t*>(base + 240) &&
                p.animation_label_lookup) {
                // Native HUD init searches drums, leaving split GF label slots empty.
                const auto lookup =
                    reinterpret_cast<int (*)(void*, const char*)>(at(p.animation_label_lookup));
                auto* gfm = find(node, "gdg_gauge_gfm");
                auto* eff = find(node, "gdg_gauge_effgf00");
                if (safe_scissor_node(gfm) && safe_scissor_node(eff)) {
                    const int lo = lookup(gfm, "min");
                    const int hi = lookup(gfm, "max");
                    if (lo >= 0 && lo < hi && lookup(eff, "min") == lo && lookup(eff, "max") == hi) {
                        memory<int32_t>(base + 232) = lo;
                        memory<int32_t>(base + 236) = hi;
                        memory<uint8_t*>(base + 224) = gfm;
                        memory<uint8_t*>(base + 240) = eff;
                        auto* gfm_tint = find(gfm, "gdg_sgau_gau00.png");
                        auto* eff_tint = find(eff, "gdg_sgau_gau00.png");
                        if (safe_scissor_node(gfm_tint) && safe_scissor_node(eff_tint) &&
                            !memory<uint8_t*>(base + 248) && !memory<uint8_t*>(base + 256)) {
                            memory<uint8_t*>(base + 248) = gfm_tint;
                            memory<uint8_t*>(base + 256) = eff_tint;
                            // Invalidate the last tint index once so the native update colors both new targets.
                            memory<uint8_t>(p.hud_gauge_state + 2975 + i) = 0xFF;
                        }
                    }
                }
            }
            node[target::layout::playback_flags] |= 0x80u;
            gauge_clips[i][j] = node;
        }
    }
}

inline intptr_t(__fastcall* native_sprite_scissor_clip)(void*);
inline intptr_t __fastcall sprite_scissor_set_hook(int x, int y, int w, int h);
inline intptr_t __fastcall sprite_scissor_clip_hook(void* node) {
    if (!safe_scissor_node(static_cast<const uint8_t*>(node)))
        return 0;
    if (admitted && config.guitar_two_player) {
        for (size_t i = 0; i < 2; ++i) {
            for (size_t j = 0; j < 2; ++j) {
                if (node == gauge_clips[i][j]) {
                    // Native layout centers the 300x28 masks at (330,44) and (952,44). Scissor Y is bottom-up.
                    const int center_x = i == 0 ? 330 : 952;
                    return sprite_scissor_set_hook(center_x - 150, 662, 300, 28);
                }
            }
        }
    }
    return native_sprite_scissor_clip(node);
}

inline intptr_t(__fastcall* native_sprite_scissor_set)(int, int, int, int);
inline intptr_t __fastcall sprite_scissor_set_hook(int x, int y, int w, int h) {
    const bool full_reset = (x == 0 && y == 0 && w >= 1280 && h >= 720);
    in_sprite_scissor_set = true;
    want_scissor_test = !full_reset;
    const intptr_t res = native_sprite_scissor_set(x, y, w, h);
    in_sprite_scissor_set = false;
    return res;
}

inline constexpr auto options_p2_slot = +[](InlineContext& c) {
    const auto& p = target::get();
    const bool single_slot_arena = config.guitar_two_player && admitted &&
                                   memory<uint32_t>(p.cabinet_instrument) == 1 &&
                                   memory<uint32_t>(p.entry_machine) == 3;
    memory<uint8_t>(p.options_p2_active) = single_slot_arena ? 0u : uint8_t(c.rax & 0xFFu);
};

inline constexpr auto audio_pan_check = +[](InlineContext& c) {
    const auto& p = target::get();
    const uint32_t cab_inst = memory<uint32_t>(p.cabinet_instrument);
    const uint32_t mch = memory<uint32_t>(p.entry_machine);
    const size_t idx =
        c.index() ? (c.index() - 1) : resolve_site(c, p.guitar_audio_pan_checks);
    const bool is_init = (idx + 1 == p.guitar_audio_pan_checks.size());
    bool both_active =
        p.player_active && memory<uint8_t>(p.player_active) && memory<uint8_t>(p.player_active + 1);
    if (!both_active && p.selection_owner) {
        const auto* owner = memory<const uint8_t*>(p.selection_owner);
        if (owner)
            both_active = *reinterpret_cast<const unsigned*>(owner + target::layout::selection::p2_active) != 0;
    }
    const bool in_preview = options_open || (p.options_preview_silent && memory<uint8_t>(p.options_preview_silent) != 0);
    c.rax = should_force_dual_audio(config.guitar_two_player, cab_inst, mch, admitted, both_active, in_preview, is_init)
                ? 0u
                : uint64_t(mch);
};

inline constexpr auto entry_plan_commit_hook = +[](InlineContext& c) {
    const auto& p = target::get();
    const int slot = int(c.r13);
    if (admitted && login.phase == LoginPhase::Active && (slot == 0 || slot == 1) && c.rbx) {
        if (entry_ui.plan_commit_pending[slot] >= 0) {
            *reinterpret_cast<int*>(c.rbx + target::layout::login::plan_cursor) =
                entry_ui.plan_commit_pending[slot];
            entry_ui.plan_commit_pending[slot] = -1;
            c.rdi = 1;
        }
    }
    if ((c.rdi & 0xFFFFFFFFu) == 0)
        c.ip = reinterpret_cast<uintptr_t>(at(p.entry_plan_skip));
};

inline constexpr auto entry_session_guard_hook = +[](InlineContext& c) {
    const auto& p = target::get();
    if (!c.rax) {
        c.ip = reinterpret_cast<uintptr_t>(at(p.entry_session_allow));
        return;
    }
    const uint8_t inst = *reinterpret_cast<const uint8_t*>(c.rax + target::layout::entry_instrument);
    const bool dm_linked =
        (*reinterpret_cast<const uint8_t*>(c.rax + target::layout::login::session_connected) != 0) ||
        (p.session_peer.address &&
         reinterpret_cast<unsigned char(__fastcall*)()>(at(p.session_peer.address))() != 0);
    if (inst != 1 || should_allow_three_player_session(config.guitar_two_player, admitted, dm_linked))
        c.ip = reinterpret_cast<uintptr_t>(at(p.entry_session_allow));
};

inline int(__fastcall* original_entry_message)(int, int);
inline int __fastcall entry_message_detour(int slot, int msg_id) {
    if (slot == 0 || slot == 1)
        entry_ui.msg_id[slot] = msg_id;
    return original_entry_message(slot, msg_id);
}

inline constexpr bool entry_touch_btn_valid(int page, int btn, int table_count) noexcept {
    return page > 0 && page <= 11 && btn >= 0 && btn < table_count;
}

inline char(__fastcall* original_entry_touch_hold)(int);
inline char __fastcall entry_touch_hold_detour(int btn) {
    if (admitted && login.phase == LoginPhase::ClaimingSide)
        return 0;
    const auto& p = target::get();
    const int page = p.entry_panel ? memory<int>(p.entry_panel) : 0;
    const int count = (page > 0 && page <= 11 && p.entry_touch_button_counts)
                          ? memory<int>(p.entry_touch_button_counts + size_t(page) * sizeof(int))
                          : 0;
    if (!entry_touch_btn_valid(page, btn, count))
        return 0;
    if (admitted && login.phase == LoginPhase::Active && (page == 8 || page == 6))
        return 0;
    return original_entry_touch_hold(btn);
}

inline char(__fastcall* original_entry_touch_hit)(int, int, char);
inline char __fastcall entry_touch_hit_detour(int btn, int page, char play_anim) {
    if (admitted && login.phase == LoginPhase::ClaimingSide)
        return 0;
    const auto& p = target::get();
    const int count = (page > 0 && page <= 11 && p.entry_touch_button_counts)
                          ? memory<int>(p.entry_touch_button_counts + size_t(page) * sizeof(int))
                          : 0;
    if (!entry_touch_btn_valid(page, btn, count))
        return 0;
    if (admitted && login.phase == LoginPhase::Active && (page == 8 || page == 6))
        return 0;
    return original_entry_touch_hit(btn, page, play_anim);
}

inline int64_t(__fastcall* original_entry_board_info)(int, const void*);
inline int64_t __fastcall entry_board_info_hook(int slot, const void* info) {
    const auto& p = target::get();
    auto copy_raw_info = [&](int s) {
        if (!info || (s != 0 && s != 1))
            return;
        const auto* bytes = static_cast<const uint8_t*>(info);
        auto& dst = entry_ui.player_info[s];
        dst.skill = *reinterpret_cast<const int*>(bytes + 4);
        const char* nm = *reinterpret_cast<const char* const*>(bytes + 0x10);
        const char* ttl = *reinterpret_cast<const char* const*>(bytes + 0x18);
        if (nm)
            strncpy_s(dst.name, sizeof(dst.name), nm, _TRUNCATE);
        else
            dst.name[0] = 0;
        if (ttl)
            strncpy_s(dst.title, sizeof(dst.title), ttl, _TRUNCATE);
        else
            dst.title[0] = 0;
        dst.valid = true;
    };
    if (slot == 1 && p.entry_board_names && p.entry_board_titles && p.entry_board_skills) {
        constexpr size_t stride = target::layout::login::entry_board_text_stride;
        char saved_name[stride]{};
        char saved_title[stride]{};
        std::memcpy(saved_name, at(p.entry_board_names), stride);
        std::memcpy(saved_title, at(p.entry_board_titles), stride);
        const int saved_skill = memory<int>(p.entry_board_skills);

        copy_raw_info(1);
        const int64_t res = original_entry_board_info(slot, info);

        std::memcpy(at(p.entry_board_names + stride), at(p.entry_board_names), stride);
        std::memcpy(at(p.entry_board_titles + stride), at(p.entry_board_titles), stride);
        const int slot1_skill = info ? *reinterpret_cast<const int*>(static_cast<const uint8_t*>(info) + 4)
                                     : memory<int>(p.entry_board_skills);
        memory<int>(p.entry_board_skills + sizeof(int)) = slot1_skill;
        if (entry_ui.player_info[1].name[0] == 0) {
            std::memcpy(entry_ui.player_info[1].name, at(p.entry_board_names + stride), stride);
            entry_ui.player_info[1].name[stride - 1] = 0;
        }
        if (entry_ui.player_info[1].title[0] == 0) {
            std::memcpy(entry_ui.player_info[1].title, at(p.entry_board_titles + stride), stride);
            entry_ui.player_info[1].title[stride - 1] = 0;
        }
        entry_ui.player_info[1].skill = slot1_skill;
        entry_ui.player_info[1].valid = true;

        std::memcpy(at(p.entry_board_names), saved_name, stride);
        std::memcpy(at(p.entry_board_titles), saved_title, stride);
        memory<int>(p.entry_board_skills) = saved_skill;
        return res;
    }
    const int64_t res = original_entry_board_info(slot, info);
    if (slot == 0) {
        copy_raw_info(0);
        if (p.entry_board_names && entry_ui.player_info[0].name[0] == 0) {
            constexpr size_t stride = target::layout::login::entry_board_text_stride;
            std::memcpy(entry_ui.player_info[0].name, at(p.entry_board_names), stride);
            entry_ui.player_info[0].name[stride - 1] = 0;
        }
        if (p.entry_board_skills && entry_ui.player_info[0].skill == 0)
            entry_ui.player_info[0].skill = memory<int>(p.entry_board_skills);
        entry_ui.player_info[0].valid = true;
    }
    return res;
}

inline constexpr auto entry_abort_check = +[](InlineContext& c) {
    const auto& p = target::get();
    auto& abort_flag = *reinterpret_cast<int*>(c.rdi + target::layout::login::abort_flag);
    if (config.guitar_two_player && admitted && login.should_hold_entry_abort()) {
        abort_flag = 0;
        c.ip = reinterpret_cast<uintptr_t>(at(p.entry_abort_skip));
        return;
    }
    if (abort_flag != int(c.rsi))
        c.ip = reinterpret_cast<uintptr_t>(at(p.entry_abort_skip));
};

// Split sprites resolve their textures by each player's selected skin ID.
inline constexpr auto split_effect_skin = +[](InlineContext& c) {
    const auto machine = memory<uint32_t>(target::get().entry_machine);
    c.cmp32(admitted && split_result() ? 0u : machine, 3u);
};

// Replaces the original `mov ebp,eax; test r13d,r13d` with a two-player 2D hit
// dispatch. r13d = player index, r12d = lane mask, [rsp+0xD0] = open flag.
inline constexpr auto hit_dispatch = +[](InlineContext& c) {
    c.rbp = uint32_t(c.rax);
    const uint32_t player_idx = uint32_t(c.r13);
    c.cmp32(player_idx, 0);
    if (player_idx >= 2 || !admitted || !split_result())
        return;
    const auto& p = target::get();
    if (!p.hit_effect_2d_table || !p.animation_label || !p.hit_effect_2d_short_age)
        return;
    auto** table = reinterpret_cast<uint8_t**>(at(p.hit_effect_2d_table));
    if (!table || !table[0])
        return;
    constexpr size_t player_slots = 360;
    const uint32_t lane_mask = uint32_t(c.r12);
    const bool open = *reinterpret_cast<const uint8_t*>(c.native_rsp() + 0xD0) != 0;
    const auto label = reinterpret_cast<void (*)(void*, const char*)>(at(p.animation_label));
    bool triggered = false;
    for (uint32_t lane = 0; lane < 5; ++lane) {
        if (!(lane_mask & (1u << lane)) && lane_mask != 0 && !open)
            continue;
        uint8_t* node = table[player_idx * player_slots + 3 + lane];
        if (!safe_scissor_node(node))
            continue;
        label(node, "open00");
        const uintptr_t short_age =
            p.hit_effect_2d_short_age + player_idx * (player_slots * sizeof(uintptr_t)) + lane * 4;
        memory<int32_t>(short_age) = 0;
        memory<int32_t>(short_age - sizeof(int32_t) * 9) = 1;
        triggered = true;
    }
    // Skip the single-player 3D burst only after a native split effect starts.
    if (triggered) {
        // Native absolute offset aligns the split layout flash center at logical y615 to fret line y568.
        if (p.result_set_offset) {
            if (uint8_t* layout = table[player_idx * player_slots + 1]; safe_scissor_node(layout)) {
                reinterpret_cast<void (*)(void*, float, float, float)>(at(p.result_set_offset))(layout, 0.f, -47.f,
                                                                                                0.f);
            }
        }
        c.cmp32(1, 0);
    }
};

inline void configure(std::vector<InlineHook>& hooks) {
    if (!config.guitar_two_player)
        return;
    const auto& p = target::get();
    const target::Site* const sites[]{
        &p.entry_single_store,  &p.guitar_open_options,  &p.guitar_options_p2_slot, &p.guitar_login_dispatch,
        &p.guitar_card_read,    &p.guitar_layout_init,   &p.guitar_lane_back,       &p.guitar_lane_front,
        &p.guitar_input_tail,   &p.guitar_skin_init,     &p.guitar_mix_store,       &p.guitar_hud_init,
        &p.guitar_hud_ready,    &p.guitar_result_asset,  &p.guitar_result_panels,   &p.guitar_result_preference,
        &p.guitar_result_lookup, &p.entry_plan_commit,   &p.entry_session_guard,    &p.entry_abort_check};
    const InlineHandler fns[]{entry_store,  open_options,     options_p2_slot, login_dispatch,
                              card_read,    layout_init,      lane_pass<false>, lane_pass<true>,
                              input_tail,   skin_init,        system_mix,       hud_init,
                              lane_pass<true>, result_asset,  result_version,   result_version,
                              result_lookup, entry_plan_commit_hook, entry_session_guard_hook, entry_abort_check};
    for (size_t i = 0; i < std::size(sites); ++i)
        hooks.push_back({sites[i], fns[i]});
    bind_sites(hooks, p.guitar_card_readers, card_readers), bind_sites(hooks, p.guitar_style, initial_option),
        bind_sites(hooks, p.guitar_hud_checks, lane_pass<false>), bind_sites(hooks, p.guitar_common_load, common_load),
        bind_sites(hooks, p.guitar_audio_pan_checks, audio_pan_check);
    hooks.push_back({&p.guitar_hit_layout, lane_pass<true>});
    hooks.push_back({&p.guitar_hit_dispatch, hit_dispatch});
    hooks.push_back({&p.guitar_attack_skin, split_effect_skin});
    hooks.push_back({&p.guitar_combo_skin, split_effect_skin});
}

inline void register_extra_hooks(const target::Profile& p, std::vector<DiagnosticHook>& scenes,
                                 std::vector<InlineHook>& /*hooks*/) {
    if (!config.guitar_two_player)
        return;
    auto push = [&](const target::Site& site, auto* fn, auto** orig) {
        if (site.address)
            scenes.push_back(bind_hook(site, reinterpret_cast<void*>(fn), reinterpret_cast<void**>(orig)));
    };
    push(p.guitar_diff_input, guitar_diff_input_hook, &native_guitar_diff_input);
    push(p.song_select_update, song_select_update_hook, &native_song_select_update);
    push(p.sprite_scissor_clip, sprite_scissor_clip_hook, &native_sprite_scissor_clip);
    push(p.sprite_scissor_set, sprite_scissor_set_hook, &native_sprite_scissor_set);
    push(p.entry_message_hook, entry_message_detour, &original_entry_message);
    push(p.entry_touch_hit, entry_touch_hit_detour, &original_entry_touch_hit);
    push(p.entry_touch_hold, entry_touch_hold_detour, &original_entry_touch_hold);
    push(p.entry_board_info, entry_board_info_hook, &original_entry_board_info);
}
} // namespace gd::guitar
