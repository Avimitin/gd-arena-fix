#pragma once
#include "../src/guitar_two_player.h"

extern "C" void gd_entry_count_probe(void* block);

// Run only the native slot computation inside the isolated --verify-image
// mapping. It needs no linked services, hardware or game imports.
static void verify_entry_count(bool hooked) {
    using namespace gd;
    const auto& p = target::get();
    const auto count = p.entry_session + target::layout::entry_local_count;
    for (auto va : {p.entry_machine, p.entry_instrument_source, p.entry_owner, p.entry_single_flag, count})
        check(VirtualAlloc(at(va), 16, MEM_COMMIT, PAGE_READWRITE) != nullptr, "commit isolated entry globals");
    memory<void*>(p.entry_owner) = at(p.entry_session);
    auto& end = memory<uint8_t>(p.entry_count_end);
    const auto saved = end;
    end = 0xc3;
    FlushInstructionCache(GetCurrentProcess(), &end, 1);
    for (unsigned machine : {1u, 2u, 3u})
        for (unsigned instrument : {0u, 1u}) {
            memory<uint32_t>(p.entry_machine) = machine;
            memory<uint8_t>(p.entry_instrument_source) = uint8_t(instrument);
            memory<uint8_t>(p.entry_single_flag) = 0;
            memory<uint32_t>(count) = 0;
            guitar::hud_ready = true;
            guitar::player = {};
            guitar::player.ready = true;
            gd_entry_count_probe(at(p.entry_count_begin));
            const bool two = instrument == 1 && (machine == 1 || (hooked && machine == 3));
            check(memory<uint32_t>(count) == (two ? 2u : 1u), "native entry computed the expected local slot count");
        }
    end = saved;
    FlushInstructionCache(GetCurrentProcess(), &end, 1);
    puts(hooked ? "PASS: native ARENA Guitar entry offers two slots, drum remains one"
                : "PASS: unmodified native ARENA Guitar entry offers one slot");
}

// Exercise the game's transform setters on isolated animation nodes.
// Only the name lookup needs a stand-in for the AVS import.
static void verify_skill_disc() {
    using namespace gd::target::layout;
    alignas(8) uint8_t nodes[4][animation_size]{}, tracks[4][track_size]{};
    auto lookup = [](void* node, const char* name) -> void* {
        return strcmp(name, "gdg_nr_t_skl02.png") == 0 ? node : nullptr;
    };
    for (int i = 0; i < 4; ++i) {
        anim_field<void*>(nodes[i], track) = tracks[i];
        nodes[i][transform_flags] = 3;
        if (i)
            anim_field<void*>(tracks[i], track_rotation) = tracks[i];
    }
    auto adjust = [&] { gd::guitar::adjust_skill_disc(nodes[0], lookup); };
    std::array<uint8_t, animation_size> original{};
    memcpy(original.data(), nodes[0], animation_size);
    adjust();
    check(!memcmp(nodes[0], original.data(), animation_size), "a single disc stays unchanged");
    for (int i = 0; i < 3; ++i)
        anim_field<void*>(nodes[i], sibling) = nodes[i + 1];
    anim_field<void*>(tracks[3], track_rotation) = nullptr;
    adjust();
    check(nodes[1][transform_flags] == 3 && nodes[2][transform_flags] == 3,
          "an unexpected fourth sprite leaves earlier siblings visible");
    anim_field<void*>(tracks[3], track_rotation) = tracks[3];
    adjust();
    check(nodes[0][transform_flags] == 3 && nodes[1][transform_flags] == 2 && nodes[2][transform_flags] == 2 &&
              nodes[3][transform_flags] == 2,
          "only the unrotated skill disc remains visible");
    const float zoom = anim_field<float>(nodes[0], 0x120);
    check(zoom > 1.90f && zoom < 1.92f && zoom == anim_field<float>(nodes[0], 0x124) &&
              std::abs(anim_field<float>(nodes[0], 0x110) + 131.489f * zoom) < .01f &&
              std::abs(anim_field<float>(nodes[0], 0x114) - 131.489f * zoom) < .01f,
          "the loaded disc center coincides with the gauge after scaling");
}

static void verify_guitar_lanes(bool hooked) {
    using namespace gd;
    const auto& p = target::get();
    for (auto va : {p.cabinet_instrument, p.guitar_layout, p.entry_machine})
        check(VirtualAlloc(at(va), 16, MEM_COMMIT, PAGE_READWRITE) != nullptr, "commit isolated lane globals");
    auto origin = reinterpret_cast<float(__fastcall*)(int)>(at(p.guitar_lane_origin));
    auto project = reinterpret_cast<int(__fastcall*)(int, int, int, int)>(at(p.guitar_projection));
    auto& layout = memory<uint8_t>(p.guitar_layout);
    auto& p2 = memory<uint8_t>(p.guitar_layout + target::layout::guitar_p2_from_layout);
    memory<uint32_t>(p.cabinet_instrument) = 1;
    memory<uint32_t>(p.entry_machine) = 3;
    layout = 0;
    p2 = 1;
    check(origin(0) == 285 && origin(1) == 953, "native two-player Guitar origins");
    const int split = project(340, 520, 260, 0);
    layout = 1;
    p2 = 0;
    auto init = [&]() {
        layout = 1;
        InlineContext c{};
        c.r9 = reinterpret_cast<uintptr_t>(&layout) - target::layout::play_layout;
        auto& reset = reinterpret_cast<uint8_t*>(c.r9)[target::layout::play_reset];
        reset = 42;
        if (hooked) {
            guitar::layout_init(c);
            uint32_t version[5]{0, 0, 0, 0, 0x4000};
            c.rcx = reinterpret_cast<uintptr_t>(version);
            guitar::lane_pass<false>(c);
            check(bool(c.flags & 64) == bool(layout), "rear lane dispatch follows gameplay layout");
            c.rcx = 0;
            c.rdx = reinterpret_cast<uintptr_t>(version);
            guitar::lane_pass<true>(c);
            check(bool(c.flags & 64) == bool(layout), "front lane dispatch follows gameplay layout");
            check(reset == 0, "layout hook replays native reset");
        }
    };
    init();
    const int solo = project(340, 520, 260, 0);
    check(origin(0) == 619 && origin(1) == 1487 && solo != split, "solo ARENA retains its own projection");
    p2 = 1;
    init();
    check(origin(0) == (hooked ? 285 : 619) && origin(1) == (hooked ? 953 : 1487),
          "only active P2 selects native split Guitar origins");
    check(project(340, 520, 260, 0) == (hooked ? split : solo) && layout == !hooked,
          "native projection matches the lane layout for the current song");
    memory<uint32_t>(p.cabinet_instrument) = 0;
    init();
    check(origin(0) == 619, "Drum cabinet remains untouched");
    if (hooked) {
        verify_skill_disc();
        check(!strcmp(static_cast<const char*>(at(p.guitar_result_common)), "game_common_10") &&
                  !strcmp(static_cast<const char*>(at(p.guitar_result_live)), "result_live10"),
              "native result asset names match the profile");
        auto& p1 = memory<uint8_t>(p.player_active);
        const auto previous = p1;
        for (unsigned mask = 0; mask < 32; ++mask) {
            memory<uint32_t>(p.cabinet_instrument) = mask & 1;
            memory<uint32_t>(p.entry_machine) = mask & 2 ? 3 : 2;
            layout = !(mask & 4);
            p1 = !!(mask & 8);
            p2 = !!(mask & 16);
            const bool split = mask == 31;
            InlineContext c{};
            guitar::result_asset(c);
            check(c.rcx == reinterpret_cast<uintptr_t>(at(split ? p.guitar_result_common : p.guitar_result_live)),
                  "two active guitars select the split result asset");
            uint32_t version[5]{0, 0, 0, 0, 0x4000};
            c.rcx = reinterpret_cast<uintptr_t>(version);
            guitar::result_version(c);
            check(bool(c.flags & 64) == !split, "panel lookup follows the result asset");
            c.rdx = reinterpret_cast<uintptr_t>("gdg_live_nr_hantei00.png");
            guitar::result_lookup(c);
            check(c.ip == reinterpret_cast<uintptr_t>(at(p.result_find_child)) &&
                      !strcmp(reinterpret_cast<const char*>(c.rdx),
                              split ? "gdg_nr_hantei00.png" : "gdg_live_nr_hantei00.png"),
                  "judgment labels use the selected layout's sprite");
            const auto other = reinterpret_cast<uintptr_t>("gdg_rs_count");
            c.rdx = other;
            guitar::result_lookup(c);
            check(c.rdx == other, "unchanged result child names pass through");
            const auto digit = reinterpret_cast<uintptr_t>("rs00-com_num01c_00.png");
            c.rdx = digit;
            guitar::result_lookup(c);
            check(c.rdx == digit && c.ip == (split ? reinterpret_cast<uintptr_t>(guitar::result_skill_digit)
                                                   : reinterpret_cast<uintptr_t>(at(p.result_find_child))),
                  "only the split total-skill lookup adjusts the disc");
            c.rdx = reinterpret_cast<uintptr_t>("00-gdg_nr_t_skl_en.png");
            guitar::result_lookup(c);
            check(c.ip == reinterpret_cast<uintptr_t>(at(p.result_find_child)),
                  "animated gauge quarters use the original lookup");
            c.rdx = reinterpret_cast<uintptr_t>("00-gdg_live_nr_skl_cl_00.png");
            guitar::result_lookup(c);
            if (split) {
                check(c.ip == reinterpret_cast<uintptr_t>(guitar::result_skill_color) &&
                          !strcmp(reinterpret_cast<const char*>(c.rdx), "00-gdg_nr_skl_cl_00.png"),
                      "only a split result rebinds the skill texture on the common node");
            } else
                check(c.ip == reinterpret_cast<uintptr_t>(at(p.result_find_child)), "solo skill art stays native");
        }
        p1 = previous;
        memory<uint32_t>(p.cabinet_instrument) = 0;
    }
    p2 = layout = 0;
    if (hooked)
        puts("PASS: P2 active selects native split origins and perspective, solo and drum unaffected");
}

namespace guitar_test {
inline uint64_t down;
inline int read(uint32_t id, bool* state, float*) {
    *state = (down & (1ull << id)) != 0;
    return 0;
}
inline void (*shutdown_sdk)();
inline int init(uint32_t version, void (*on_shutdown)(), void* out) {
    auto& sdk = *static_cast<gd::guitar::Sdk*>(out);
    check(version == 0 && sdk.size == sizeof(sdk), "negotiate Spice SDK v0 with caller size");
    shutdown_sdk = on_shutdown;
    sdk.button = read;
    return 0;
}
inline std::vector<std::array<int, 3>> writes;
inline void set_option(int side, int index, int value) {
    writes.push_back({side, index, value});
}
inline std::vector<std::string> toasts;
inline int __cdecl show_toast(int, const char* msg) {
    if (msg)
        toasts.emplace_back(msg);
    return 0;
}
inline std::vector<std::pair<unsigned, uint8_t>> reader_ctrls;
inline std::vector<int> started_reads;
inline std::vector<unsigned> hw_poll_calls;
inline uint8_t hw_device_error = 0;
inline std::array<int, 2> hw_poll_res{1, 1};
inline std::array<int, 2> hw_poll_kind{0, 0};
inline std::array<std::array<uint8_t, 8>, 2> hw_poll_uid{};
inline uint8_t __fastcall mock_device_error(unsigned) {
    return hw_device_error;
}
inline int __fastcall mock_read_ctrl(unsigned unit, uint8_t enable) {
    reader_ctrls.emplace_back(unit, enable);
    return 0;
}
inline int __fastcall mock_start_read(int slot) {
    started_reads.push_back(slot);
    return 0;
}
inline int __fastcall mock_poll_hw(unsigned slot, uint8_t* uid, int* kind) {
    hw_poll_calls.push_back(slot);
    if (slot < 2 && hw_poll_res[slot] == 0) {
        std::memcpy(uid, hw_poll_uid[slot].data(), 8);
        *kind = hw_poll_kind[slot];
        return 0;
    }
    std::memset(uid, 0, 8);
    *kind = 0;
    return slot < 2 ? hw_poll_res[slot] : 1;
}
inline void exercise() {
    using namespace gd::guitar;
    check(connect(nullptr) != 0 && !reader.load(), "missing SDK leaves P2 unavailable");
    check(connect([](uint32_t, void (*)(), void*) { return 0; }) != 0, "SDK must supply the button reader");
    check(connect(init) == 0 && reader.load() == read && !axes.load() && !toast.load(),
          "button-only SDK is sufficient");
    check(shutdown_sdk != nullptr, "register SDK shutdown callback");
    shutdown_sdk();
    check(!reader.load() && !axes.load() && !toast.load(), "shutdown drops SDK callbacks");
    PlayerInput sample;
    unsigned mask = 0;
    down = 1ull << Start;
    check(sample.sample(read, mask) && sample.ready && !sample.start_pressed,
          "held Start on initial connect does not synthesize a rising edge");
    down = 0;
    check(sample.sample(read, mask) && !sample.start_pressed, "Start release clears edge");
    down = 1ull << Start;
    check(sample.sample(read, mask) && sample.start_pressed, "Start rising edge reports start_pressed");
    check(sample.sample(read, mask) && !sample.start_pressed, "held Start does not repeat start_pressed");
    down = 0;
    sample.sample(read, mask);
    for (unsigned frets = 0; frets < 32; ++frets) {
        down = uint64_t(frets) << Red;
        sample.sample(read, mask);
        check(mask == frets, "P2 independent fret combinations including open");
        for (auto direction : {PickUp, PickDown}) {
            down = (uint64_t(frets) << Red) | (1ull << direction);
            sample.sample(read, mask);
            check(mask == (frets | 0x80u | (direction == PickUp ? 32u : 64u)), "pick edge and direction");
            sample.sample(read, mask);
            check(!(mask & 128), "held pick does not repeat");
        }
    }
    down = 1ull << WailUp;
    sample.sample(read, mask);
    check(sample.tilt(nullptr) == std::array<int, 3>{0, -3023, 0}, "P2 digital wail up");
    down = 1ull << WailDown;
    sample.sample(read, mask);
    check(sample.tilt(nullptr) == std::array<int, 3>{-3023, 3024, 0}, "P2 digital wail down");
    down = 0;
    sample.sample(read, mask);
    check(sample.tilt([](uint32_t id, float* a) {
        *a = float(id - 4) * 0.5f;
        return 0;
    }) == std::array<int, 3>{-3023, 0, 3024},
          "P2 analog wail uses the second guitar's X/Y/Z axes");
    check(!sample.sample(nullptr, mask) && !mask && !sample.ready, "SDK loss clears the controller");
    down = 0;

    // Pure LoginCoordinator & async entry helper unit checks.
    {
        LoginCoordinator lc;
        const std::array<uint8_t, 8> uid1{1, 2, 3, 4, 5, 6, 7, 8};
        const std::array<uint8_t, 8> uid2{9, 10, 11, 12, 13, 14, 15, 16};
        check(lc.phase == LoginPhase::WaitingFirst && !lc.controller_muted(0) && !lc.controller_muted(1),
              "initial WaitingFirst leaves both controllers unmuted");
        lc.latch_first_card(uid1.data(), 2);
        check(lc.phase == LoginPhase::ClaimingSide && lc.controller_muted(0) && lc.controller_muted(1) &&
                  lc.should_skip_slot(0) && lc.should_skip_slot(1) && lc.reader_suppressed_for(0) &&
                  lc.reader_suppressed_for(1),
              "ClaimingSide holds card, suppresses readers, and blocks native slot dispatch");
        check(lc.on_claim_inputs(0x10u, 0u) == -1 && lc.phase == LoginPhase::ClaimingSide,
              "Pink alone without Pick does not claim side");
        check(lc.on_claim_inputs(0u, 0x10u | 0x20u) == 1 && lc.phase == LoginPhase::Active &&
                  lc.first_owner == 1 && !lc.p2_active_controls() && !lc.controller_muted(1) &&
                  !lc.controller_muted(0) && !lc.should_skip_slot(0) && !lc.should_skip_slot(1),
              "P2 Pink+Pick claims Right slot 1 and enters concurrent Active phase for both slots");
        std::array<uint8_t, 8> out_uid{};
        int out_kind = 0;
        check(!lc.consume_pending_card(0, out_uid.data(), out_kind) &&
                  lc.consume_pending_card(1, out_uid.data(), out_kind) && out_uid == uid1 && out_kind == 2 &&
                  lc.reader0_handoff && lc.need_arm_handoff && lc.reader_suppressed_for(1) &&
                  !lc.reader_suppressed_for(0),
              "latched card delivers strictly to claimed slot 1 and immediately arms reader 0 handoff for slot 0");
        auto act = lc.sync_steps(1, 8, 1, 5, nullptr, uid1.data());
        check(lc.phase == LoginPhase::Active && lc.second_owner() == 0 && lc.reader0_handoff &&
                  act.started_second && act.wake_slot == 0 && act.enable_reader0 == 1 &&
                  !lc.controller_muted(0) && !lc.controller_muted(1),
              "while P2 is in PIN (step 8), P1 handoff is active concurrently");
        check(!lc.on_second_card_polled(uid1.data()) && lc.reader0_handoff,
              "re-tapping Card #1 while first_owner is in PIN is deduplicated and keeps handoff active");
        check(lc.on_second_card_polled(uid2.data()) && !lc.reader0_handoff,
              "distinct Card #2 logs directly into remaining slot asynchronously with no Pink+Pick confirm");
        act = lc.sync_steps(8, 15, 5, 5, uid2.data(), uid1.data());
        check(lc.phase == LoginPhase::Active && !lc.allow_solo_start(1, 8, 15),
              "P2 finishing while P1 is in PIN keeps Active phase without solo start");
        act = lc.sync_steps(15, 15, 5, 5, uid2.data(), uid1.data());
        check(lc.phase == LoginPhase::Done && !lc.controller_muted(0) && !lc.controller_muted(1),
              "both players completing login transitions cleanly to Done");

        // Start button claiming + edge-latching across phase transitions + solo start + step==1 idle handling.
        LoginCoordinator lc2;
        check(lc2.on_claim_inputs(0u, 0u, true, false) == -1 && lc2.phase == LoginPhase::WaitingFirst,
              "held Title Start latches while not in ClaimingSide");
        lc2.latch_first_card(uid1.data(), 1);
        check(lc2.on_claim_inputs(0u, 0u, true, false) == -1 && lc2.phase == LoginPhase::ClaimingSide,
              "still-held Start from Title does not misfire on ClaimingSide");
        check(lc2.on_claim_inputs(0u, 0u, false, false) == -1 && lc2.phase == LoginPhase::ClaimingSide,
              "releasing Start clears edge latch");
        check(lc2.on_claim_inputs(0u, 0u, true, false) == 0 && lc2.phase == LoginPhase::Active &&
                  lc2.first_owner == 0,
              "fresh P1 Start press claims Left slot 0 and enters Active");

        LoginCoordinator lc3;
        lc3.latch_first_card(uid2.data(), 1);
        check(lc3.on_claim_inputs(0u, 0u, false, true) == 1 && lc3.phase == LoginPhase::Active &&
                  lc3.first_owner == 1,
              "fresh P2 Start press claims Right slot 1 and enters Active");

        LoginCoordinator lc4;
        lc4.sync_steps(1, 1, 1, 1);
        check(lc4.phase == LoginPhase::WaitingFirst, "step==1 idle waiting does not leave WaitingFirst");
        lc4.sync_steps(2, 1, 1, 1);
        check(lc4.phase == LoginPhase::Active && lc4.first_owner == 0 && lc4.reader0_handoff &&
                  !lc4.allow_solo_start(0, 2, 1),
              "step>=2 starts Active for the active slot and arms handoff while partner is idle");
        act = lc4.sync_steps(15, 1, 1, 1);
        check(lc4.phase == LoginPhase::Active && lc4.reader0_handoff && lc4.allow_solo_start(0, 15, 1),
              "finished first player allows solo start while partner remains idle");
        act = lc4.sync_steps(15, 2, 1, 1);
        check(!lc4.reader0_handoff && act.stopped_handoff && !lc4.allow_solo_start(0, 15, 2),
              "handoff and solo start stop once second slot becomes active (step>=2)");
        act = lc4.sync_steps(17, 1, 1, 1);
        check(lc4.phase == LoginPhase::WaitingFirst && act.timed_out_first,
              "first player timeout while second slot is idle resets to WaitingFirst");

        // Pure Entry UI grid/cursor/3P helpers.
        constexpr std::array<int, 12> expected_codes{1, 5, 9, 2, 6, 10, 3, 7, 11, 8, 0, 4};
        for (int i = 0; i < 12; ++i)
            check(pin_grid_keycode(i) == expected_codes[size_t(i)], "pin_grid_keycode matches native tenkey map");
        check(pin_grid_keycode(-1) == -1 && pin_grid_keycode(12) == -1, "pin_grid_keycode rejects out-of-range");
        check(step_pin_cursor(0, -1, -1) == 0 && step_pin_cursor(0, 1, 0) == 1 && step_pin_cursor(1, 0, 1) == 4 &&
                  step_pin_cursor(11, 1, 1) == 11 && step_pin_cursor(9, 2, 0) == 11,
              "step_pin_cursor clamps cleanly on 3x4 grid");
        check(step_plan_cursor(0, -1, 4) == 0 && step_plan_cursor(0, 1, 4) == 1 &&
                  step_plan_cursor(3, 1, 4) == 3 && step_plan_cursor(2, 1, 0) == 0,
              "step_plan_cursor clamps cleanly to option count");
        check(native_entry_page(3, 10, 0, 0, 0, 0) == 4 && native_entry_page(3, 12, 0, 0, 0, 0) == 5 &&
                  native_entry_page(7, 0, 3, 0, 0, 0) == 6 && native_entry_page(8, 0, 0, 1, 0, 0) == 8,
              "new card, confirmation, registration and returning PIN have distinct native touch pages");
        check(native_entry_page(14, 0, 0, 0, 18, 7) == 0 && native_entry_page(14, 0, 0, 0, 18, 8) == 0 &&
                  native_entry_page(14, 0, 0, 0, 17, 8) == -1 && native_entry_page(15, 0, 0, 0, 18, 8) == -1,
              "only an active play plan uses native page zero");
        int rows[6]{};
        constexpr int coin_only[]{5, 0, 0, 0, 0, 6};
        check(plan_rows(coin_only, 6, rows) == 2 && plan_touch_y(rows[0]) == 315 &&
                  plan_touch_y(rows[1]) == 1075 && plan_touch_y(-1) == -1 && plan_touch_y(6) == -1,
              "native Light and Cancel stay at the first and last touch positions");
        check(should_allow_three_player_session(true, true, true) &&
                  !should_allow_three_player_session(false, true, true) &&
                  !should_allow_three_player_session(true, false, true) &&
                  !should_allow_three_player_session(true, true, false),
              "should_allow_three_player_session requires 2P enabled, admitted, and DM peer linked");

        constexpr int pin_digits[10]{4, 3, 7, 0, 2, 6, 9, 1, 5, 8};
        constexpr std::array<int, 10> expected_buttons{3, 7, 4, 1, 0, 8, 5, 2, 9, 6};
        std::array<int, 10> by_digit{};
        check(pin_button_indices(pin_digits, by_digit) && by_digit == expected_buttons,
              "pin_button_indices inverts native keypad digit-to-button map");
        constexpr int dup_digits[10]{4, 3, 7, 0, 2, 6, 9, 1, 5, 5};
        constexpr int neg_digits[10]{4, -1, 7, 0, 2, 6, 9, 1, 5, 8};
        constexpr int big_digits[10]{4, 3, 7, 0, 2, 6, 9, 1, 5, 10};
        check(!pin_button_indices(dup_digits, by_digit) &&
                  !pin_button_indices(neg_digits, by_digit) &&
                  !pin_button_indices(big_digits, by_digit),
              "pin_button_indices rejects duplicate, negative and >9 digits");
        check(!pin_button_indices(nullptr, by_digit), "pin_button_indices rejects null input");
    }

    // Pure DoublePurpleTracker & OptionsInputIsolation unit checks (Item 2).
    {
        DoublePurpleTracker dp;
        check(!dp.sample(0x10u, 1.0), "first Pink press arms tracker without triggering");
        check(!dp.sample(0x10u, 1.1), "held Pink does not re-trigger");
        check(!dp.sample(0x00u, 1.2), "release clears prev_pink");
        check(dp.sample(0x10u, 1.3), "second Pink press within 0.40s triggers gesture");
        check(!dp.sample(0x00u, 1.4) && !dp.sample(0x10u, 2.0), "slow Pink press > 0.40s re-arms instead of firing");
        check(!dp.sample(0x00u, 2.1) && dp.sample(0x10u, 2.3), "subsequent fast press fires");

        const auto p1_iso = resolve_options_inputs(true, false, 0x15u, 0x05u, 0x20u, 0x20u, 0x3fu, 0x3fu);
        check(p1_iso.p1_held == 0x15u && p1_iso.p1_presses == 0x05u && p1_iso.p1_cab_held == 0x20u &&
                  p1_iso.p2_mask == 0u && p1_iso.p2_presses == 0u,
              "P1 options mode leaves P1 intact and mutes 100% of P2");

        const auto p2_iso = resolve_options_inputs(true, true, 0x1fu, 0x1fu, 0xffu, 0xffu, 0x35u, 0x24u);
        check(p2_iso.p1_held == 0x35u && p2_iso.p1_presses == 0x24u && p2_iso.p1_cab_held == 0u &&
                  p2_iso.p1_cab_presses == 0u && p2_iso.p2_mask == 0x35u,
              "P2 options mode zeroes P1 cabinet and mirrors P2 full held/presses to drive options widget");
    }

    // Pure DiffInputState, filter_diff_inputs, compute_diff_cell_rects, and dual audio checks (Items 3 & 6).
    {
        DiffInputState ds;
        ds.begin_frame(2, 5);
        check(!ds.debounce_frame, "song wheel frame is not debounced");
        ds.end_frame(2);
        ds.begin_frame(3, 5);
        check(ds.debounce_frame, "first frame entering diff grid triggers 1-frame debounce");
        ds.end_frame(3);
        ds.begin_frame(3, 5);
        check(!ds.debounce_frame, "subsequent diff grid frame clears debounce");

        const auto db = filter_diff_inputs(0, true, 0xffu, 0xffu, 0u, 0x63u, 0u, 0x63u);
        check(!db.cab1 && !db.cab2 && !db.gtr1 && !db.gtr2, "debounce suppresses all diff inputs for 1 frame");

        const auto p1_f = filter_diff_inputs(0, false, 0x40u, 0x80u, 0x00u, 0x61u, 0x10u, 0x62u);
        check(p1_f.cab1 == 0x40u && p1_f.gtr1 == 0x61u && p1_f.cab2 == 0u && p1_f.gtr2 == 0u,
              "diff input player 0 isolates P1 and zeroes P2");

        const auto p1_pink = filter_diff_inputs(0, false, 0x185u, 0x40u, 0x10u, 0x6fu, 0u, 0u);
        check(p1_pink.gtr1 == 0x0cu && p1_pink.cab1 == 0x05u,
              "holding Pink strips 0x63 from guitar presses and 0x1E0 from cabinet presses");

        const auto p2_pink = filter_diff_inputs(1, false, 0x40u, 0x121u, 0u, 0x61u, 0x10u, 0x6bu);
        check(p2_pink.cab1 == 0u && p2_pink.gtr1 == 0u && p2_pink.gtr2 == 0x08u && p2_pink.cab2 == 0x01u,
              "diff input player 1 isolates P2 and strips 0x63 on Pink hold");

        const RECT cell{100, 200, 300, 320};
        const auto sep = compute_diff_cell_rects(cell, false);
        const auto sh = compute_diff_cell_rects(cell, true);
        check(sep.p1.left == 100 && sep.p2.left == 100 && sh.p1.left == 100 && sh.p2.left == 106 &&
                  sh.p2.top == 206 && sh.p2.right == 294 && sh.p2.bottom == 314,
              "shared difficulty cell insets P2 inside P1");

        check(diff_grid_active(9, 3, true) && !diff_grid_active(7, 3, true) && !diff_grid_active(7, 2, true) &&
                  !diff_grid_active(9, 3, false),
              "diff grid activates only for stage 9 mode 3 with P2 present");
        const RECT guitar_basic = diff_cell(0, 0);
        const RECT guitar_master = diff_cell(0, 3);
        const RECT bass_basic = diff_cell(1, 0);
        const RECT bass_master = diff_cell(1, 3);
        check(guitar_basic.left == 1145 && guitar_basic.top == 766 && bass_master.left == 1425 &&
                  bass_master.top == 166,
              "diff cells use native 1920x1080 Guitar Basic and Bass Master origins");
        check(guitar_master.top < guitar_basic.top && bass_master.top < bass_basic.top,
              "diff cells order Basic before Master for Guitar and Bass");
        check(guitar_basic.right <= bass_basic.left && guitar_master.right <= bass_master.left,
              "diff cells order Guitar before Bass at Basic and Master rows");
        check(guitar_basic.right > guitar_basic.left && guitar_basic.bottom > guitar_basic.top &&
                  bass_master.right > bass_master.left && bass_master.bottom > bass_master.top,
              "diff cells have positive Guitar and Bass extents");
        check(diff_cell(0, 1).bottom <= guitar_basic.top && bass_master.bottom <= diff_cell(1, 2).top,
              "diff cells vertically separate adjacent difficulty levels");

        check(should_force_dual_audio(true, 1, 3, false, false, false, true),
              "init pan check forces dual L/R audio in 2P GF config");
        check(should_force_dual_audio(true, 1, 3, false, false, true, true),
              "init pan check forces dual L/R audio even if preview flag is set");
        check(should_force_dual_audio(true, 1, 3, true, true, false, false),
              "runtime pan check splits L/R when both GF players are active");
        check(!should_force_dual_audio(true, 1, 3, true, true, true, false),
              "runtime pan check stays mono during Settings preview");
        check(!should_force_dual_audio(true, 1, 3, true, false, false, false),
              "solo GF play stays mono");
        check(!should_force_dual_audio(false, 1, 3, true, true, false, true),
              "disabled guitar_two_player never alters audio pan check");
    }
}
} // namespace guitar_test
static void guitar_two_player_test() {
    guitar_test::exercise();
    using namespace gd;
    guitar::OptionEditor::Block a{}, b{};
    a[16] = 4;
    b[16] = 6;
    b.back() = 19;
    {
        guitar::OptionEditor editing;
        editing.begin(a, b);
        check(a[16] == 6 && a.back() == 19, "settings opens the second player's complete option record");
        a[16] = 12;
        editing.begin(a, b);
        editing.finish(a, b, true);
        editing.begin(a, b);
        a[16] = 9;
        editing.finish(a, b, false);
    }
    check(a[16] == 4 && b[16] == 12 && !a.back() && b.back() == 19, "settings writes return to their own record");
    const auto saved_profile = target::selected;
    const auto saved_game = game;
    const auto saved_config = config;
    auto fixture = *target::supported[0];
    uint32_t machine{};
    uint8_t instrument{}, single{};
    game = nullptr;
    fixture.preferred_base = 0;
    fixture.selection_owner = 0;
    fixture.card_slots = 0;
    fixture.guitar_options = 0;
    fixture.guitar_gesture_p1 = 0;
    fixture.guitar_gesture_p2 = 0;
    fixture.p1_cabinet_input = 0;
    fixture.p2_cabinet_input = 0;
    fixture.p1_guitar_presses = 0;
    fixture.p2_guitar_held = 0;
    fixture.p2_guitar_presses = 0;
    fixture.entry_step_p1 = 0;
    fixture.entry_owner = 0;
    fixture.entry_gate = 0;
    fixture.entry_panel = 0;
    fixture.entry_touch_button_counts = 0;
    fixture.pin_step = 0;
    fixture.registration_step = 0;
    fixture.card_check_step = 0;
    fixture.board_step = 0;
    fixture.login_notice_step = 0;
    fixture.entry_board_names = 0;
    fixture.entry_board_titles = 0;
    fixture.entry_board_skills = 0;
    fixture.session_boards = 0;
    fixture.session_board_count = 0;
    fixture.session_peer.address = 0;
    fixture.options_p2_active = 0;
    fixture.options_preview_silent = 0;
    fixture.options_preview_check = 0;
    fixture.entry_machine = reinterpret_cast<uintptr_t>(&machine);
    fixture.entry_session = reinterpret_cast<uintptr_t>(&instrument) - target::layout::entry_instrument;
    fixture.entry_single_flag = reinterpret_cast<uintptr_t>(&single);
    target::selected = &fixture;
    config = {};
    std::vector<InlineHook> hooks;
    std::vector<DiagnosticHook> scenes;
    guitar::configure(hooks);
    guitar::register_extra_hooks(fixture, scenes, hooks);
    check(hooks.empty() && scenes.empty(), "Guitar P2 defaults off");
    guitar::admitted = guitar::second_options = true;
    guitar::login.phase = guitar::LoginPhase::Active;
    guitar::login.first_owner = 0;
    check(!guitar::p2_controls() && !guitar::p2_controls(true) && !guitar::split_result(),
          "disabled two-player mode ignores stale P2 login, settings and result state");
    config.guitar_two_player = true;
    check(!guitar::p2_controls() && guitar::p2_controls(true),
          "async Active Entry leaves p2_controls false while Settings keeps P2 routing");
    guitar::login.reset();
    check(!guitar::p2_controls() && guitar::p2_controls(true), "P2 settings only change controls in the editor");
    guitar::admitted = false;
    check(!guitar::p2_controls(true), "solo controls stay with P1");
    guitar::second_options = false;
    guitar::configure(hooks);
    guitar::register_extra_hooks(fixture, scenes, hooks);
    check(hooks.size() == 56 && scenes.size() == 8 && hooks[0].site == &fixture.entry_single_store &&
              hooks[52].site == &fixture.guitar_hit_layout && hooks[53].site == &fixture.guitar_hit_dispatch &&
              hooks[54].site == &fixture.guitar_attack_skin && hooks[55].site == &fixture.guitar_combo_skin &&
              std::any_of(hooks.begin(), hooks.end(),
                          [&](const InlineHook& h) { return h.site == &fixture.guitar_card_read; }) &&
              std::any_of(hooks.begin(), hooks.end(),
                          [&](const InlineHook& h) { return h.site == &fixture.entry_plan_commit; }) &&
              std::any_of(hooks.begin(), hooks.end(),
                          [&](const InlineHook& h) { return h.site == &fixture.entry_session_guard; }) &&
              std::any_of(hooks.begin(), hooks.end(),
                          [&](const InlineHook& h) { return h.site == &fixture.entry_abort_check; }) &&
              std::any_of(hooks.begin(), hooks.end(),
                          [&](const InlineHook& h) { return h.site == &fixture.guitar_options_p2_slot; }) &&
              std::any_of(hooks.begin(), hooks.end(),
                          [&](const InlineHook& h) { return h.site == &fixture.guitar_audio_pan_checks[0]; }) &&
              std::any_of(scenes.begin(), scenes.end(),
                          [&](const DiagnosticHook& d) { return d.address == fixture.guitar_diff_input.address; }) &&
              std::any_of(scenes.begin(), scenes.end(),
                          [&](const DiagnosticHook& d) { return d.address == fixture.entry_touch_hold.address; }) &&
              std::any_of(scenes.begin(), scenes.end(),
                          [&](const DiagnosticHook& d) { return d.address == fixture.entry_board_info.address; }) &&
              std::any_of(scenes.begin(), scenes.end(),
                          [&](const DiagnosticHook& d) { return d.address == fixture.sprite_scissor_set.address; }),
          "entry, card read, layout, audio pan, async entry, diff input and scissor hooks registered");
    uint32_t source = 0, version[5]{};
    fixture.entry_instrument_source = reinterpret_cast<uintptr_t>(&source);
    for (source = 0; source < 2; ++source)
        for (auto model : {0x3000u, 0x4000u}) {
            version[4] = model;
            InlineContext c{};
            c.rcx = reinterpret_cast<uintptr_t>(version);
            guitar::card_readers(c);
            check(bool(c.flags & 64) == (source == 0 && model == 0x4000),
                  "only ARENA Guitar overrides the reader check");
        }
    guitar::hud_ready = true;
    for (machine = 0; machine <= 4; ++machine)
        for (instrument = 0; instrument <= 2; ++instrument)
            for (unsigned prior : {0u, 1u})
                for (bool valid : {false, true}) {
                    single = uint8_t(prior);
                    InlineContext c{};
                    c.rcx = prior || machine == 2 || machine == 3;
                    c.rax = valid ? fixture.entry_session : 0;
                    c.flags = 0x246;
                    auto expected = c;
                    if (valid && machine == 3 && instrument == 1 && !prior)
                        expected.rcx = 0;
                    guitar::player = {};
                    guitar::player.ready = true;
                    hooks[0].handler(c);
                    check(single == expected.rcx && !memcmp(&expected, &c, sizeof(c)),
                          "only ARENA Guitar can expand and all other registers survive");
                }
    instrument = 1;
    machine = 3;
    single = 0;
    InlineContext solo{};
    solo.rax = fixture.entry_session;
    solo.rcx = 1;
    guitar::player = {};
    guitar::entry_store(solo);
    check(single == 0 && guitar::admitted, "ARENA 2P GF admits entry unconditionally without Start hold");
    single = 0;
    solo.rcx = 1;
    guitar::hud_ready = false;
    guitar::player = {};
    guitar::entry_store(solo);
    check(single == 1 && !guitar::admitted, "missing split HUD prevents P2 entry");
    uint32_t mix = 0, cabinet = 1;
    fixture.cabinet_instrument = reinterpret_cast<uintptr_t>(&cabinet);
    fixture.guitar_mix = reinterpret_cast<uintptr_t>(&mix);
    {
        uint32_t title = 0x16;
        int tilt[3]{};
        unsigned inputs[10]{};
        unsigned cab[10]{};
        uint8_t gesture_p1 = 0, gesture_p2 = 0;
        std::vector<uint8_t> entry_steps(target::layout::login::player_stride + 1);
        fixture.attract_state = reinterpret_cast<uintptr_t>(&title);
        fixture.p1_instrument_input = reinterpret_cast<uintptr_t>(inputs);
        fixture.p1_guitar_presses = reinterpret_cast<uintptr_t>(&inputs[3]);
        fixture.p2_guitar_held = reinterpret_cast<uintptr_t>(&inputs[5]);
        fixture.p2_guitar_presses = reinterpret_cast<uintptr_t>(&inputs[8]);
        fixture.p1_cabinet_input = reinterpret_cast<uintptr_t>(&cab[3]);
        fixture.p2_cabinet_input = reinterpret_cast<uintptr_t>(&cab[8]);
        fixture.guitar_gesture_p1 = reinterpret_cast<uintptr_t>(&gesture_p1);
        fixture.guitar_gesture_p2 = reinterpret_cast<uintptr_t>(&gesture_p2);
        fixture.entry_step_p1 = reinterpret_cast<uintptr_t>(entry_steps.data());
        fixture.guitar_p2_tilt = reinterpret_cast<uintptr_t>(tilt);
        guitar::hud_ready = true;
        guitar::player = {};
        guitar::reset_login_state(false);
        guitar::reader.store(guitar_test::read);
        guitar_test::toasts.clear();
        guitar::toast.store(guitar_test::show_toast);
        auto poll = [&](unsigned button) {
            guitar_test::down = button < 32 ? (uint64_t{1} << button) : (uint64_t{1} << button);
            InlineContext c{};
            c.rbp = 1;
            c.rsi = reinterpret_cast<uintptr_t>(&inputs[1]);
            guitar::input_tail(c);
            check(c.rsi == reinterpret_cast<uintptr_t>(&inputs[6]) && c.ip == fixture.guitar_input_fold,
                  "P2 follows the native second record");
            return c.rdi;
        };
        check(!poll(guitar::Red) && !poll(guitar::Start) && guitar_test::toasts.empty(),
              "title screen never arms or emits Start toggle toast");
        title = 0;
        check(!poll(guitar::Green), "P2 cannot play on a solo entry");
        guitar::admitted = true;
        guitar::login.phase = guitar::LoginPhase::Active;
        guitar::login.first_owner = 0;
        guitar::login.reader0_handoff = true;
        poll(guitar::Red);
        check(poll(guitar::Start) == 0x90 && (inputs[6] & 0x80),
              "P2 Start rising edge during reader handoff synthesizes Pink + Pick");
        check(poll(guitar::Start) == 0, "held P2 Start does not repeat handoff guest confirm");
        guitar::login.reader0_handoff = false;
        guitar::login.phase = guitar::LoginPhase::Active;
        {
            std::vector<uint8_t> mock_owner(target::layout::login::player_stride * 2, 0);
            uintptr_t owner_ptr = reinterpret_cast<uintptr_t>(mock_owner.data());
            std::vector<uint8_t> mock_pins(target::layout::login::pin_stride * 2, 0);
            std::vector<uint8_t> mock_pay(target::layout::login::payment_stride * 2, 0);
            fixture.entry_owner = reinterpret_cast<uintptr_t>(&owner_ptr);
            fixture.pin_step = reinterpret_cast<uintptr_t>(mock_pins.data());
            fixture.entry_step_p1 = reinterpret_cast<uintptr_t>(mock_pay.data());
            mock_owner[target::layout::login::dispatcher] = 8;
            *reinterpret_cast<int*>(mock_pins.data()) = 1;
            auto* p2_pl = mock_owner.data() + target::layout::login::player_stride;
            p2_pl[target::layout::login::dispatcher] = 14;
            *reinterpret_cast<int*>(mock_pay.data() + target::layout::login::payment_stride) = 18;
            auto* p2_plan = p2_pl + target::layout::login::plan;
            *reinterpret_cast<int*>(p2_plan + target::layout::login::plan_step) = 8;
            *reinterpret_cast<int*>(p2_plan + target::layout::login::plan_option_count) = 4;
            *reinterpret_cast<int*>(p2_plan + target::layout::login::plan_option_ids) = 0;      // Standard (disabled: 0 coin)
            *reinterpret_cast<int*>(p2_plan + target::layout::login::plan_option_ids + 4) = 5;  // Light (enabled: 1 credit)
            *reinterpret_cast<int*>(p2_plan + target::layout::login::plan_option_ids + 8) = 6;  // Cancel
            *reinterpret_cast<int*>(p2_plan + target::layout::login::plan_coin_light) = 1;
            guitar::entry_ui.reset();

            check(poll(guitar::Pink) == 0u && guitar::entry_ui.plan_commit_pending[1] == -1,
                  "disabled zero-credit plan option does not latch commit");
            inputs[0] = 0x40u; // P1 PickDown -> col 1
            inputs[3] = 0x40u;
            check(poll(guitar::Green) == 0u && inputs[0] == 0u && inputs[3] == 0u &&
                      guitar::entry_ui.pin_cursor[0] == 1 && guitar::entry_ui.plan_cursor[1] == 1 &&
                      *reinterpret_cast<int*>(p2_plan + target::layout::login::plan_cursor) == 1,
                  "concurrent PIN (P1) and Plan (P2, plan_st==8) navigate independently and suppress raw inputs");
            inputs[0] = 0x10u; // P1 Pink -> keycode(1) == 5
            inputs[3] = 0x10u;
            check(poll(guitar::Pink) == 0u && guitar::entry_ui.pop_keypad(0) == 5 &&
                      guitar::entry_ui.plan_commit_pending[1] == 1,
                  "concurrent PIN (P1) queues digit while enabled Plan (P2) latches commit");
            inputs[0] = inputs[3] = 0u;

            *reinterpret_cast<int*>(p2_plan + target::layout::login::plan_option_count) = 6;
            const int coin_ids[6] = {5, 0, 0, 0, 0, 6};
            std::memcpy(p2_plan + target::layout::login::plan_option_ids, coin_ids, sizeof(coin_ids));
            guitar::entry_ui.reset();
            poll(0u);
            check(poll(guitar::Green) == 0u && guitar::entry_ui.plan_cursor[1] == 1 &&
                      *reinterpret_cast<int*>(p2_plan + target::layout::login::plan_cursor) == 5,
                  "coin-only menu moves directly from Light to Cancel in native slot 5");
            check(poll(guitar::Pink) == 0u && guitar::entry_ui.plan_commit_pending[1] == 5,
                  "coin-only Cancel commits the native slot instead of a padding row");
            poll(0u);

            std::vector<uint8_t> mock_regs(target::layout::login::registration_stride * 2, 0);
            fixture.registration_step = reinterpret_cast<uintptr_t>(mock_regs.data());
            mock_owner[target::layout::login::dispatcher] = 7;
            *reinterpret_cast<int*>(mock_regs.data()) = 1;
            guitar::entry_ui.reset();
            inputs[0] = 0x10u; // P1 Pink -> keycode(0) == 1
            inputs[3] = 0x10u;
            check(poll(guitar::Red) == 0u && guitar::entry_ui.pop_keypad(0) == 1,
                  "unregistered card new PIN (disp==7, reg_st==1) routes Pink to keypad queue");
            *reinterpret_cast<int*>(mock_regs.data()) = 3;
            inputs[0] = 0x40u; // P1 PickDown -> cursor 1
            inputs[3] = 0x40u;
            check(poll(guitar::Red) == 0u && guitar::entry_ui.pin_cursor[0] == 1,
                  "confirm new PIN (disp==7, reg_st==3) navigates tenkey grid");
            inputs[0] = inputs[3] = 0u;
            guitar::entry_ui.reset();
            fixture.registration_step = 0;
            fixture.entry_owner = 0;
            fixture.pin_step = 0;
            fixture.entry_step_p1 = reinterpret_cast<uintptr_t>(entry_steps.data());
        }
        guitar::login.phase = guitar::LoginPhase::Done;
        poll(guitar::Red);
        check(poll(guitar::Start) == 0, "P2 Start outside reader handoff does not synthesize 0x90");
        check(poll(guitar::PickUp) == 0xa0 && poll(guitar::PickDown) == 0xc0 && (inputs[6] & 128),
              "opposite picks on adjacent polls both reach judgment");
        inputs[0] = 0x15;
        inputs[3] = 0x05;
        guitar::options_open = true;
        guitar::second_options = false;
        check(!poll(guitar::Red) && !poll(guitar::Pink) && inputs[0] == 0x15 && !gesture_p2,
              "P1 options mode 100% mutes P2 held, presses, and P2 gesture");
        guitar::second_options = true;
        cab[0] = 0xffu;
        cab[3] = 0xffu;
        gesture_p1 = 1;
        inputs[6] = ~0u;
        check(poll(guitar::Green) == 2 && inputs[0] == 2 && inputs[3] == 2 && cab[0] == 0 && cab[3] == 0 &&
                  !gesture_p1,
              "P2 options mode zeroes P1 cabinet/gesture and mirrors P2 full held/presses to drive options widget");
        check(poll(guitar::Green) == 2 && inputs[0] == 2 && inputs[3] == 0,
              "held P2 button keeps full held bit in P1 slot without repeating edge press");
        check(poll(guitar::Pink) == 16 && inputs[0] == 16 && inputs[3] == 16,
              "P2 options press mirrors Pink held and edge");
        guitar::end_options(false);
        guitar::disconnect();
        check(!poll(guitar::Red) && !guitar::player.ready, "SDK loss releases P2 during a song");
        guitar_test::down = 0;
        guitar_test::toasts.clear();
        guitar::admitted = guitar::hud_ready = false;
        fixture.attract_state = 0;
        fixture.p1_instrument_input = 0;
        fixture.p1_guitar_presses = 0;
        fixture.p2_guitar_held = 0;
        fixture.p2_guitar_presses = 0;
        fixture.p1_cabinet_input = 0;
        fixture.p2_cabinet_input = 0;
        fixture.guitar_gesture_p1 = 0;
        fixture.guitar_gesture_p2 = 0;
        fixture.entry_step_p1 = 0;
        fixture.guitar_p2_tilt = 0;
    }
    std::vector<uint8_t> dispatch(target::layout::login::player_stride + 1);
    std::vector<uint8_t> slots(fixture.card_slot_stride * 2);
    auto slot_state = [&](unsigned s) -> int& {
        return *reinterpret_cast<int*>(slots.data() + s * fixture.card_slot_stride);
    };
    auto slot_uid = [&](unsigned s) -> uint8_t* {
        return slots.data() + s * fixture.card_slot_stride + target::layout::card_slot_uid;
    };
    int release_enabled = 1;
    uint8_t(__fastcall * dev_err_slot)(unsigned) = guitar_test::mock_device_error;
    int(__fastcall * read_ctrl_slot)(unsigned, uint8_t) = guitar_test::mock_read_ctrl;
    fixture.card_slots = reinterpret_cast<uintptr_t>(slots.data());
    fixture.card_release_enabled = reinterpret_cast<uintptr_t>(&release_enabled);
    fixture.card_device_error_import = reinterpret_cast<uintptr_t>(&dev_err_slot);
    fixture.card_read_ctrl_import = reinterpret_cast<uintptr_t>(&read_ctrl_slot);
    fixture.card_start_read = reinterpret_cast<uintptr_t>(guitar_test::mock_start_read);
    fixture.card_poll_hardware = reinterpret_cast<uintptr_t>(guitar_test::mock_poll_hw);
    auto tick_slot = [&](unsigned slot, uint8_t s0, uint8_t s1) {
        dispatch.front() = s0;
        dispatch.back() = s1;
        InlineContext c{};
        c.r14 = reinterpret_cast<uintptr_t>(slot ? &dispatch.back() : &dispatch.front());
        c.rbx = slot;
        guitar::login_dispatch(c);
        check(c.rax == (slot ? s1 : s0) * 3u, "replay login dispatch lookup");
        return c.ip == fixture.guitar_login_next;
    };
    auto tick = [&](uint8_t first, uint8_t second) { return tick_slot(1, first, second); };
    auto read_card = [&](unsigned slot, std::array<uint8_t, 8>& out_uid, int& out_kind) {
        InlineContext c{};
        c.rcx = slot;
        c.rdx = reinterpret_cast<uintptr_t>(out_uid.data());
        c.r8 = reinterpret_cast<uintptr_t>(&out_kind);
        guitar::card_read(c);
        return int(c.rax);
    };
    constexpr std::array<uint8_t, 8> p1_card{1, 2, 3, 4, 5, 6, 7, 8};
    constexpr std::array<uint8_t, 8> p2_card{9, 10, 11, 12, 13, 14, 15, 16};
    auto clear_login = [&] {
        guitar::reset_login_state(false);
        guitar::admitted = true;
        std::fill(slots.begin(), slots.end(), uint8_t(0));
        guitar_test::reader_ctrls.clear();
        guitar_test::started_reads.clear();
        guitar_test::hw_poll_calls.clear();
        guitar_test::toasts.clear();
        guitar_test::hw_device_error = 0;
        guitar_test::hw_poll_res = {1, 1};
        guitar_test::hw_poll_kind = {0, 0};
        guitar_test::hw_poll_uid = {};
        release_enabled = 1;
    };
    // 1. Card-first concurrent flow: Card #1 latched -> P1 claims Left -> reader0 handoff armed immediately
    //    while P1 is still in PIN -> duplicate UID rejected -> distinct Card #2 accepted into P2 asynchronously.
    clear_login();
    guitar::toast.store(guitar_test::show_toast);
    slot_state(0) = 4;
    slot_state(1) = 1;
    std::array<uint8_t, 8> uid{};
    int kind = 99;
    guitar_test::hw_poll_res[0] = 0;
    guitar_test::hw_poll_kind[0] = 2;
    guitar_test::hw_poll_uid[0] = p1_card;
    check(read_card(0, uid, kind) == 1 && uid == std::array<uint8_t, 8>{} &&
              guitar::login.phase == guitar::LoginPhase::ClaimingSide &&
              guitar::login.first_uid == p1_card,
          "Card #1 is latched without releasing slot 0 until P1/P2 chooses side");
    check(tick_slot(0, 0, 0) && tick_slot(1, 0, 0),
          "both login slots pause during ClaimingSide");
    check(guitar::login.on_claim_inputs(0x10u | 0x20u, 0u) == 0 &&
              guitar::login.phase == guitar::LoginPhase::Active && guitar::login.first_owner == 0 &&
              !guitar::p2_controls(),
          "P1 Pink+Pick claims slot 0 (Left) and enters Active");
    check(read_card(1, uid, kind) == 1 && read_card(0, uid, kind) == 0 && uid == p1_card && kind == 2 &&
              guitar::login.reader0_handoff && !guitar::login.need_arm_handoff &&
              guitar_test::started_reads == std::vector<int>{1} &&
              guitar_test::reader_ctrls == std::vector<std::pair<unsigned, uint8_t>>{{0u, uint8_t(1)}},
          "latched Card #1 delivers to slot 0 and immediately wakes slot 1 & enables reader 0");
    guitar_test::hw_poll_res[0] = 1;
    slot_state(0) = 5;
    std::memcpy(slot_uid(0), p1_card.data(), 8);
    check(!tick_slot(0, 8, 0) && !tick_slot(1, 8, 0) &&
              guitar::login.phase == guitar::LoginPhase::Active && guitar::login.reader0_handoff,
          "both slots run concurrently while P1 is in PIN and P2 handoff stays active");
    guitar_test::hw_poll_res[0] = 0;
    guitar_test::hw_poll_kind[0] = 2;
    guitar_test::hw_poll_uid[0] = p1_card;
    guitar_test::hw_poll_calls.clear();
    check(read_card(0, uid, kind) == 1 && kind == 0 && uid == std::array<uint8_t, 8>{} &&
              guitar_test::hw_poll_calls.empty(),
          "slot 0 card reads are blocked during P2 handoff");
    check(read_card(1, uid, kind) == 1 && kind == 0 && uid == std::array<uint8_t, 8>{} &&
              guitar_test::hw_poll_calls == std::vector<unsigned>{1, 0} && guitar::login.reader0_handoff,
          "duplicate P1 UID on shared reader 0 is ignored while P1 is still in PIN");
    guitar_test::hw_poll_calls.clear();
    guitar_test::hw_poll_res[1] = 0;
    guitar_test::hw_poll_kind[1] = 2;
    guitar_test::hw_poll_uid[1] = p1_card;
    check(read_card(1, uid, kind) == 1 && kind == 0 && uid == std::array<uint8_t, 8>{} &&
              guitar_test::hw_poll_calls == std::vector<unsigned>{1} && guitar::login.reader0_handoff,
          "duplicate P1 UID on reader 1 is ignored");
    guitar_test::hw_poll_calls.clear();
    guitar_test::hw_poll_res[1] = 1;
    guitar_test::hw_poll_uid[0] = p2_card;
    guitar_test::hw_poll_kind[0] = 3;
    check(read_card(1, uid, kind) == 0 && uid == p2_card && kind == 3 && !guitar::login.reader0_handoff &&
              guitar_test::hw_poll_calls == std::vector<unsigned>{1, 0} &&
              guitar_test::reader_ctrls.back() == std::pair<unsigned, uint8_t>{0u, uint8_t(0)} &&
              guitar_test::toasts.empty(),
          "distinct P2 UID on shared reader 0 is accepted while P1 is in PIN and ends handoff");
    check(!tick(8, 8) && guitar::login.phase == guitar::LoginPhase::Active &&
              !tick(15, 8) && guitar::login.phase == guitar::LoginPhase::Active &&
              !tick(15, 15) && guitar::login.phase == guitar::LoginPhase::Done,
          "both players progress concurrently and finish into Done");
    // 1b. Card-first: P2 claims Right (slot 1) first -> Card #2 logs directly into P1 (slot 0) concurrently!
    clear_login();
    slot_state(0) = 4;
    slot_state(1) = 4;
    guitar_test::hw_poll_res[0] = 0;
    guitar_test::hw_poll_kind[0] = 2;
    guitar_test::hw_poll_uid[0] = p2_card;
    check(read_card(0, uid, kind) == 1 && guitar::login.phase == guitar::LoginPhase::ClaimingSide,
          "Card #1 latched before P2 side claim");
    check(guitar::login.on_claim_inputs(0u, 0x10u | 0x40u) == 1 &&
              guitar::login.phase == guitar::LoginPhase::Active && guitar::login.first_owner == 1,
          "P2 Pink+Pick claims slot 1 (Right)");
    guitar_test::hw_poll_res[0] = 1;
    slot_state(0) = 1;
    check(read_card(0, uid, kind) == 1 && read_card(1, uid, kind) == 0 && uid == p2_card && kind == 2 &&
              guitar::login.reader0_handoff && guitar_test::started_reads.back() == 0,
          "claimed Card #1 delivers strictly to slot 1 and wakes slot 0 immediately");
    slot_state(1) = 5;
    std::memcpy(slot_uid(1), p2_card.data(), 8);
    check(!tick_slot(0, 0, 8) && !tick_slot(1, 0, 8), "both slots dispatch concurrently during P2 login");
    guitar_test::hw_poll_res[0] = 0;
    guitar_test::hw_poll_uid[0] = p2_card;
    guitar_test::hw_poll_kind[0] = 2;
    check(read_card(1, uid, kind) == 1 && read_card(0, uid, kind) == 1,
          "re-tapping P2 card is rejected on slot 0 while P2 is active");
    guitar_test::hw_poll_uid[0] = p1_card;
    check(read_card(0, uid, kind) == 0 && uid == p1_card && !guitar::login.reader0_handoff,
          "distinct Card #2 goes straight into slot 0 without Pink+Pick");
    check(!tick_slot(0, 15, 15) && guitar::login.phase == guitar::LoginPhase::Done,
          "both slots complete concurrently");
    // 2. Concurrent P1 Guest -> P2 Card on reader 0 (slot 0 must not steal P2's card).
    clear_login();
    slot_state(0) = 1;
    slot_state(1) = 1;
    check(!tick_slot(0, 2, 0) && guitar::login.phase == guitar::LoginPhase::Active &&
              guitar::login.reader0_handoff && !guitar::login.first_had_card &&
              guitar_test::started_reads == std::vector<int>{1} &&
              guitar_test::reader_ctrls == std::vector<std::pair<unsigned, uint8_t>>{{0u, uint8_t(1)}},
          "P1 guest entry immediately arms handoff for P2");
    guitar_test::hw_poll_res[0] = 0;
    guitar_test::hw_poll_uid[0] = p2_card;
    guitar_test::hw_poll_kind[0] = 2;
    guitar_test::hw_poll_calls.clear();
    check(read_card(0, uid, kind) == 1 && guitar_test::hw_poll_calls.empty(),
          "slot 0 does not steal P2's card after P1 guest entry");
    check(read_card(1, uid, kind) == 0 && uid == p2_card && kind == 2 && !guitar::login.reader0_handoff &&
              guitar_test::reader_ctrls.back() == std::pair<unsigned, uint8_t>{0, 0},
          "slot 1 receives P2 card from shared reader 0 after P1 guest");
    // 3. Concurrent P1 Card -> P2 Guest.
    clear_login();
    slot_state(0) = 5;
    std::memcpy(slot_uid(0), p1_card.data(), 8);
    slot_state(1) = 1;
    check(!tick_slot(0, 15, 0) && !tick(15, 0) && guitar::login.reader0_handoff,
          "P1 card completion keeps handoff active before P2 guest decision");
    check(!tick(15, 2) && !guitar::login.reader0_handoff &&
              guitar_test::reader_ctrls.back() == std::pair<unsigned, uint8_t>{0, 0},
          "P2 guest start ends reader handoff and disables reader 0");
    check(!tick(15, 14) && guitar::login.phase == guitar::LoginPhase::Active,
          "Active remains while P2 is in plan");
    check(!tick(15, 15) && guitar::login.phase == guitar::LoginPhase::Done, "P2 guest finishes login");
    // 4. Dual-reader compatibility.
    clear_login();
    slot_state(0) = 5;
    slot_state(1) = 5;
    check(!tick_slot(0, 15, 0) && !tick(15, 0) && !guitar::login.reader0_handoff &&
              guitar_test::reader_ctrls.empty() && guitar_test::started_reads.empty(),
          "already-present slot 1 card skips shared reader handoff");
    clear_login();
    slot_state(0) = 5;
    std::memcpy(slot_uid(0), p1_card.data(), 8);
    slot_state(1) = 1;
    check(!tick_slot(0, 15, 0) && !tick(15, 0) && guitar::login.reader0_handoff,
          "slot 1 idle starts handoff before reader 1 card arrives");
    guitar_test::hw_poll_res[1] = 0;
    guitar_test::hw_poll_uid[1] = p2_card;
    guitar_test::hw_poll_kind[1] = 1;
    guitar_test::hw_poll_calls.clear();
    check(read_card(1, uid, kind) == 0 && uid == p2_card && !guitar::login.reader0_handoff &&
              guitar_test::hw_poll_calls == std::vector<unsigned>{1} &&
              guitar_test::reader_ctrls.back() == std::pair<unsigned, uint8_t>{0, 0},
          "distinct P2 card on reader 1 is accepted directly and ends handoff");
    // 5. P2 timeout (stp == 17) & device error guard.
    clear_login();
    slot_state(0) = 5;
    slot_state(1) = 1;
    check(!tick_slot(0, 15, 0) && !tick(15, 0) && guitar::login.reader0_handoff,
          "handoff active before P2 login timeout");
    check(!tick(15, 17) && !guitar::login.reader0_handoff && guitar::login.phase == guitar::LoginPhase::Done &&
              guitar_test::reader_ctrls.back() == std::pair<unsigned, uint8_t>{0, 0},
          "P2 login timeout clears handoff, disables reader 0, and completes when P1 is ready");
    clear_login();
    guitar_test::hw_device_error = 1;
    slot_state(0) = 5;
    slot_state(1) = 1;
    check(!tick_slot(0, 15, 0) && !tick(15, 0) && guitar_test::reader_ctrls.empty(),
          "device error skips AMI2000_ReadCtrl");
    guitar::reset_login_state(false);
    // 5b. entry_store captures title/entry card from card_slots and card_read passes through during attract.
    {
        clear_login();
        guitar::hud_ready = true;
        machine = 3;
        instrument = 1;
        single = 0;
        slot_state(0) = 5;
        *reinterpret_cast<int*>(slots.data() + target::layout::card_slot_result) = 1;
        *reinterpret_cast<int*>(slots.data() + target::layout::card_slot_kind) = 2;
        slots[target::layout::card_slot_edge] = 1;
        std::memcpy(slot_uid(0), p1_card.data(), 8);
        InlineContext es{};
        es.rax = fixture.entry_session;
        es.rcx = 1;
        guitar::entry_store(es);
        check(guitar::admitted && guitar::login.phase == guitar::LoginPhase::ClaimingSide &&
                  guitar::login.first_uid == p1_card && slot_state(0) == 4 &&
                  *reinterpret_cast<int*>(slots.data() + target::layout::card_slot_result) == 0 &&
                  slots[target::layout::card_slot_edge] == 0,
              "entry_store captures card from title/entry slot and resets slot to polling");

        uint32_t attract = 0x16;
        fixture.attract_state = reinterpret_cast<uintptr_t>(&attract);
        guitar_test::hw_poll_res[0] = 0;
        guitar_test::hw_poll_uid[0] = p2_card;
        guitar_test::hw_poll_kind[0] = 1;
        check(read_card(0, uid, kind) == 0 && uid == p2_card &&
                  guitar::login.phase == guitar::LoginPhase::ClaimingSide,
              "card_read passes through natively during attract_state != 0");
        fixture.attract_state = 0;
    }
    // 5c. Async Entry UI hooks: entry_plan_commit_hook, entry_session_guard_hook, entry_touch_hit_detour,
    //     entry_message_detour, entry_board_info_hook, and EntryUiState keypad queue.
    {
        clear_login();
        guitar::login.phase = guitar::LoginPhase::Active;
        guitar::entry_ui.push_keypad(0, 5);
        guitar::entry_ui.push_keypad(1, 9);
        check(guitar::entry_ui.pop_keypad(0) == 5 && guitar::entry_ui.pop_keypad(0) == -1 &&
                  guitar::entry_ui.pop_keypad(1) == 9,
              "EntryUiState routes per-slot keypad events independently");

        alignas(8) uint8_t plan_ui[256]{};
        *reinterpret_cast<int*>(plan_ui + target::layout::login::plan_cursor) = 0;
        guitar::entry_ui.plan_commit_pending[1] = 3;
        InlineContext pc{};
        pc.r13 = 1;
        pc.rbx = reinterpret_cast<uintptr_t>(plan_ui);
        pc.rdi = 0;
        pc.ip = fixture.entry_plan_commit.address + fixture.entry_plan_commit.signature.length;
        guitar::entry_plan_commit_hook(pc);
        check(pc.rdi == 1 && *reinterpret_cast<int*>(plan_ui + target::layout::login::plan_cursor) == 3 &&
                  guitar::entry_ui.plan_commit_pending[1] == -1 &&
                  pc.ip == fixture.entry_plan_commit.address + fixture.entry_plan_commit.signature.length,
              "entry_plan_commit_hook commits pending cursor and forces EDI=1");
        pc.rdi = 0;
        guitar::entry_plan_commit_hook(pc);
        check(pc.ip == fixture.entry_plan_skip,
              "entry_plan_commit_hook jumps to entry_plan_skip when EDI==0");

        std::vector<uint8_t> entry_sess(target::layout::entry_fixture_size, 0);
        entry_sess[target::layout::entry_instrument] = 1;
        entry_sess[target::layout::login::session_connected] = 0;
        InlineContext sg{};
        sg.rax = reinterpret_cast<uintptr_t>(entry_sess.data());
        sg.ip = fixture.entry_session_guard.address + fixture.entry_session_guard.signature.length;
        guitar::entry_session_guard_hook(sg);
        check(sg.ip == fixture.entry_session_guard.address + fixture.entry_session_guard.signature.length,
              "entry_session_guard_hook preserves default guard when DM is not linked");
        entry_sess[target::layout::login::session_connected] = 1;
        guitar::entry_session_guard_hook(sg);
        check(sg.ip == fixture.entry_session_allow,
              "entry_session_guard_hook unlocks 3P session when DM peer is linked");

        // entry_abort_check prevents empty-entry abort during ClaimingSide and claim_grace_frames.
        {
            clear_login();
            const uintptr_t fallthrough = fixture.entry_abort_check.address + fixture.entry_abort_check.signature.length;
            auto& abort_flag = *reinterpret_cast<int*>(entry_sess.data() + target::layout::login::abort_flag);
            auto run_abort_check = [&]() {
                InlineContext ac{};
                ac.rdi = reinterpret_cast<uintptr_t>(entry_sess.data());
                ac.rsi = 0;
                ac.ip = fallthrough;
                guitar::entry_abort_check(ac);
                return ac.ip;
            };
            guitar::login.latch_first_card(p1_card.data(), 1);
            abort_flag = 1;
            check(run_abort_check() == fixture.entry_abort_skip && abort_flag == 0,
                  "entry_abort_check clears abort_flag and skips abort during ClaimingSide");
            guitar::login.choose_side(0);
            check(guitar::login.claim_grace_frames == 30, "choose_side arms 30-frame claim grace");
            abort_flag = 1;
            check(run_abort_check() == fixture.entry_abort_skip && abort_flag == 0 &&
                      guitar::login.claim_grace_frames == 30,
                  "entry_abort_check holds abort while card_pending is true without consuming grace");
            std::array<uint8_t, 8> tmp_uid{};
            int tmp_kind = 0;
            check(guitar::login.consume_pending_card(0, tmp_uid.data(), tmp_kind), "consume pending card");
            for (int f = 0; f < 30; ++f) {
                abort_flag = 1;
                check(run_abort_check() == fixture.entry_abort_skip && abort_flag == 0,
                      "entry_abort_check clears abort_flag during 30-frame claim grace");
            }
            check(guitar::login.claim_grace_frames == 0, "claim_grace_frames expires after 30 frames");
            abort_flag = 0;
            check(run_abort_check() == fallthrough,
                  "entry_abort_check falls through normally once grace expires and abort_flag == 0");
            abort_flag = 1;
            check(run_abort_check() == fixture.entry_abort_skip,
                  "entry_abort_check jumps to entry_abort_skip when abort_flag != 0");
            guitar::login.choose_side(0);
            guitar::login.sync_steps(2, 0, 5, 1);
            check(guitar::login.claim_grace_frames == 0, "sync_steps clears claim_grace_frames once step >= 2");
        }

        guitar::original_entry_message = +[](int, int) -> int { return 42; };
        check(guitar::entry_message_detour(1, 22) == 42 && guitar::entry_ui.msg_id[1] == 22,
              "entry_message_detour records per-slot message ID");

        check(!guitar::entry_touch_btn_valid(4, 12, 2) && !guitar::entry_touch_btn_valid(1, 1, 1) &&
                  guitar::entry_touch_btn_valid(8, 12, 13) && !guitar::entry_touch_btn_valid(0, 0, 0) &&
                  !guitar::entry_touch_btn_valid(12, 0, 1) && !guitar::entry_touch_btn_valid(8, -1, 13),
              "entry_touch_btn_valid rejects out-of-range pages and button indices");

        int mock_panel = 4;
        int btn_counts[12]{0, 1, 0, 0, 2, 2, 13, 0, 13, 0, 0, 0};
        fixture.entry_panel = reinterpret_cast<uintptr_t>(&mock_panel);
        fixture.entry_touch_button_counts = reinterpret_cast<uintptr_t>(btn_counts);

        static int touch_hold_calls = 0;
        touch_hold_calls = 0;
        guitar::original_entry_touch_hold = +[](int) -> char {
            ++touch_hold_calls;
            return 1;
        };
        guitar::original_entry_touch_hit = +[](int, int, char) -> char { return 1; };

        guitar::login.phase = guitar::LoginPhase::ClaimingSide;
        check(guitar::entry_touch_hit_detour(0, 5, 1) == 0 && guitar::entry_touch_hold_detour(1) == 0 &&
                  touch_hold_calls == 0,
              "entry_touch_hit_detour and entry_touch_hold_detour block touch hits during ClaimingSide");
        guitar::login.phase = guitar::LoginPhase::Active;
        check(guitar::entry_touch_hit_detour(0, 8, 1) == 0 && guitar::entry_touch_hit_detour(0, 6, 1) == 0 &&
                  guitar::entry_touch_hit_detour(0, 5, 1) == 1 && guitar::entry_touch_hit_detour(2, 5, 1) == 0,
              "entry_touch_hit_detour suppresses PIN pages 6/8 and out-of-bounds buttons while allowing valid non-PIN hits");

        mock_panel = 4;
        check(guitar::entry_touch_hold_detour(12) == 0 && touch_hold_calls == 0,
              "entry_touch_hold_detour rejects out-of-bounds btn=12 on page=4 without calling native");
        check(guitar::entry_touch_hold_detour(1) == 1 && touch_hold_calls == 1,
              "entry_touch_hold_detour forwards in-bounds btn=1 on non-PIN page=4");
        mock_panel = 8;
        check(guitar::entry_touch_hold_detour(1) == 0 && touch_hold_calls == 1,
              "entry_touch_hold_detour suppresses PIN page=8");
        mock_panel = 6;
        check(guitar::entry_touch_hold_detour(1) == 0 && touch_hold_calls == 1,
              "entry_touch_hold_detour suppresses new-PIN page=6");

        fixture.entry_panel = 0;
        fixture.entry_touch_button_counts = 0;

        char names[128]{};
        char titles[128]{};
        int skills[2]{};
        std::memcpy(names, "P1NAME", 7);
        std::memcpy(titles, "P1TITLE", 8);
        skills[0] = 5432;
        fixture.entry_board_names = reinterpret_cast<uintptr_t>(names);
        fixture.entry_board_titles = reinterpret_cast<uintptr_t>(titles);
        fixture.entry_board_skills = reinterpret_cast<uintptr_t>(skills);
        struct MockBoardInfo {
            int pad0 = 0;
            int skill = 8765;
            int pad1 = 0;
            const char* name = "P2NAME";
            const char* title = "P2TITLE";
        } mock_info;
        static char* g_names = nullptr;
        static char* g_titles = nullptr;
        static int* g_skills = nullptr;
        g_names = names;
        g_titles = titles;
        g_skills = skills;
        guitar::original_entry_board_info = +[](int, const void* inf) -> int64_t {
            const auto* m = static_cast<const MockBoardInfo*>(inf);
            strncpy_s(g_names, 64, m->name, _TRUNCATE);
            strncpy_s(g_titles, 64, m->title, _TRUNCATE);
            g_skills[0] = 5432; // Simulate native bug overwriting slot-0 buffer
            return 1;
        };
        check(guitar::entry_board_info_hook(1, &mock_info) == 1 &&
                  std::strcmp(names, "P1NAME") == 0 && std::strcmp(names + 64, "P2NAME") == 0 &&
                  std::strcmp(titles, "P1TITLE") == 0 && std::strcmp(titles + 64, "P2TITLE") == 0 &&
                  skills[0] == 5432 && skills[1] == 8765 && guitar::entry_ui.player_info[1].valid &&
                  guitar::entry_ui.player_info[1].skill == 8765,
              "entry_board_info_hook isolates slot-1 board info without clobbering slot-0");
        fixture.entry_board_names = 0;
        fixture.entry_board_titles = 0;
        fixture.entry_board_skills = 0;
    }
    guitar::reset_login_state(false);
    guitar::admitted = false;
    guitar::toast.store(nullptr);
    guitar_test::toasts.clear();
    fixture.guitar_option_set = reinterpret_cast<uintptr_t>(guitar_test::set_option);
    for (bool joined : {false, true})
        for (unsigned side : {0u, 1u}) {
            guitar::admitted = joined;
            guitar_test::writes.clear();
            InlineContext c{};
            c.rcx = side;
            c.rdx = 45;
            c.r8 = 2;
            guitar::initial_option(c);
            auto& writes = guitar_test::writes;
            check(writes.size() == ((joined && !side) ? 2u : 1u) && writes.front() == std::array{int(side), 45, 2} &&
                      writes.back() == std::array{int(joined || side), 45, 2},
                  "shared style mirrors once on dual entry, preserves the original call otherwise");
        }
    std::vector<uint8_t> records(target::layout::guitar_options_stride + sizeof(a));
    fixture.guitar_options = reinterpret_cast<uintptr_t>(records.data());
    unsigned owner[32]{};
    auto ptr = reinterpret_cast<uintptr_t>(owner);
    fixture.selection_owner = reinterpret_cast<uintptr_t>(&ptr);
    auto& p2 = owner[target::layout::selection::p2_active / sizeof(unsigned)];
    auto& one = records[16];
    auto& two = records[target::layout::guitar_options_stride + 16];
    for (bool joined : {false, true})
        for (p2 = 0; p2 <= 1; ++p2)
            for (unsigned side : {0u, 1u}) {
                one = 4;
                two = 6;
                guitar::admitted = joined;
                InlineContext c{};
                c.rdi = ptr;
                c.rbp = side;
                guitar::open_options(c);
                const bool edit = joined && p2 && side;
                check(c.rdx == 8 && guitar::second_options == edit && one == (edit ? 6 : 4),
                      "only native P2 settings request can switch the shared editor");
                one = 9;
                guitar::end_options(true);
                check(one == (edit ? 4 : 9) && two == (edit ? 9 : 6), "write settings to the requesting player only");
            }
    guitar::admitted = false;
    for (cabinet = 0; cabinet < 2; ++cabinet)
        for (unsigned slot : {0u, 1u, 2u})
            for (unsigned part : {7u, 8u, 9u})
                for (unsigned id : {2390u, 6010u, 6011u, 6012u, 6013u, 6014u}) {
                    InlineContext c{};
                    c.rdi = part;
                    c.rsi = slot;
                    c.rbx = id;
                    guitar::system_mix(c);
                    bool substitute = cabinet && slot == 2 && part == 8 && id >= 6011 && id <= 6013;
                    check(c.rdi == mix && mix == (substitute ? 9 : part),
                          "menu-only audio selection preserves playable tracks");
                }
    // 6. Hook-level guitar_diff_input isolation & restoration, HUD clip fix, and audio pan checks.
    {
        uint32_t cab1 = 0x1E0u, cab2 = 0x20u, p1_held = 0x10u, gtr1 = 0x67u, p2_held = 0u, gtr2 = 0x62u;
        fixture.p1_cabinet_input = reinterpret_cast<uintptr_t>(&cab1);
        fixture.p2_cabinet_input = reinterpret_cast<uintptr_t>(&cab2);
        fixture.p1_instrument_input = reinterpret_cast<uintptr_t>(&p1_held);
        fixture.p1_guitar_presses = reinterpret_cast<uintptr_t>(&gtr1);
        fixture.p2_guitar_held = reinterpret_cast<uintptr_t>(&p2_held);
        fixture.p2_guitar_presses = reinterpret_cast<uintptr_t>(&gtr2);
        p2 = 1;
        guitar::admitted = true;
        guitar::diff_state.reset();
        static struct {
            int calls = 0;
            uint32_t seen_cab1 = 0, seen_cab2 = 0, seen_gtr1 = 0, seen_gtr2 = 0;
            uint32_t *pc1 = nullptr, *pc2 = nullptr, *pg1 = nullptr, *pg2 = nullptr;
        } diff_spy;
        diff_spy = {0, 0, 0, 0, 0, &cab1, &cab2, &gtr1, &gtr2};
        guitar::native_guitar_diff_input = +[](int) -> intptr_t {
            ++diff_spy.calls;
            diff_spy.seen_cab1 = *diff_spy.pc1;
            diff_spy.seen_cab2 = *diff_spy.pc2;
            diff_spy.seen_gtr1 = *diff_spy.pg1;
            diff_spy.seen_gtr2 = *diff_spy.pg2;
            return 1;
        };
        check(guitar::guitar_diff_input_hook(0) == 1 && diff_spy.calls == 1 &&
                  diff_spy.seen_cab1 == 0u && diff_spy.seen_cab2 == 0u &&
                  diff_spy.seen_gtr1 == 0x04u && diff_spy.seen_gtr2 == 0u &&
                  cab1 == 0x1E0u && cab2 == 0x20u && gtr1 == 0x67u && gtr2 == 0x62u,
              "guitar_diff_input_hook isolates P1, strips 0x63/0x1E0 on Pink hold, and restores globals");
        check(guitar::guitar_diff_input_hook(1) == 1 && diff_spy.calls == 2 &&
                  diff_spy.seen_cab1 == 0u && diff_spy.seen_cab2 == 0x20u &&
                  diff_spy.seen_gtr1 == 0u && diff_spy.seen_gtr2 == 0x62u &&
                  cab1 == 0x1E0u && gtr1 == 0x67u,
              "guitar_diff_input_hook isolates P2 and restores globals");

        // Two aligned 256-byte gauge parents at +0xD0 per 0x1B0 player stride.
        alignas(8) uint8_t parent[2][256]{}, label[2][256]{}, eff[2][256]{};
        alignas(8) uint8_t gfm[2][256]{}, effgf00[2][256]{}, tint0[2][256]{}, tint1[2][256]{};
        int asset_dummy = 1;
        for (uint8_t* node : {parent[0], parent[1], label[0], eff[0], label[1], gfm[0], effgf00[0], tint0[0], tint1[0]})
            *reinterpret_cast<void**>(node + target::layout::asset) = &asset_dummy;
        // eff[1] has no asset pointer: a missing asset is skipped safely.
        *reinterpret_cast<uint8_t**>(parent[0] + 0) = label[0];
        *reinterpret_cast<uint8_t**>(parent[0] + 8) = eff[0];
        *reinterpret_cast<uint8_t**>(parent[1] + 0) = label[1];
        *reinterpret_cast<uint8_t**>(parent[1] + 8) = eff[1];
        *reinterpret_cast<uint8_t**>(label[0] + 0) = gfm[0];
        *reinterpret_cast<uint8_t**>(label[0] + 8) = effgf00[0];
        *reinterpret_cast<uint8_t**>(gfm[0] + 0) = tint0[0];
        *reinterpret_cast<uint8_t**>(effgf00[0] + 0) = tint1[0];
        std::vector<uint8_t> gauge(3000);
        *reinterpret_cast<uint8_t**>(gauge.data() + 0xD0u) = parent[0];
        *reinterpret_cast<uint8_t**>(gauge.data() + 0x1B0u + 0xD0u) = parent[1];
        fixture.result_find_child = reinterpret_cast<uintptr_t>(+[](uint8_t* p, const char* name) -> uint8_t* {
            if (!p || !name)
                return nullptr;
            if (std::strcmp(name, "gdg_gauge_gfm_label") == 0)
                return *reinterpret_cast<uint8_t**>(p + 0);
            if (std::strcmp(name, "gdg_gauge_effgf01") == 0)
                return *reinterpret_cast<uint8_t**>(p + 8);
            if (std::strcmp(name, "gdg_gauge_gfm") == 0)
                return *reinterpret_cast<uint8_t**>(p + 0);
            if (std::strcmp(name, "gdg_gauge_effgf00") == 0)
                return *reinterpret_cast<uint8_t**>(p + 8);
            if (std::strcmp(name, "gdg_sgau_gau00.png") == 0)
                return *reinterpret_cast<uint8_t**>(p + 0);
            return nullptr;
        });
        const auto saved_animation_label = fixture.animation_label_lookup;
        fixture.animation_label_lookup = reinterpret_cast<uintptr_t>(+[](void*, const char* name) -> int {
            return std::strcmp(name, "min") == 0 ? 60 : std::strcmp(name, "max") == 0 ? 1060 : -1;
        });
        uintptr_t fake_hud_root = 1;
        uint8_t layout_buf[4]{0, 0, 1, 0};
        cabinet = 1;
        fixture.hud_root = reinterpret_cast<uintptr_t>(&fake_hud_root);
        fixture.hud_gauge_state = reinterpret_cast<uintptr_t>(gauge.data());
        fixture.guitar_layout = reinterpret_cast<uintptr_t>(layout_buf);
        fixture.guitar_combo_players = 0;
        guitar::hud_clip_fix();
        check((label[0][target::layout::playback_flags] & 0x80u) != 0 &&
                  (eff[0][target::layout::playback_flags] & 0x80u) != 0 &&
                  (label[1][target::layout::playback_flags] & 0x80u) != 0 &&
                  (eff[1][target::layout::playback_flags] & 0x80u) == 0,
              "hud_clip_fix marks 3 valid gauge children and skips missing asset");
        check(*reinterpret_cast<uint8_t**>(gauge.data() + 224) == gfm[0] &&
                  *reinterpret_cast<uint8_t**>(gauge.data() + 240) == effgf00[0] &&
                  *reinterpret_cast<uint8_t**>(gauge.data() + 248) == tint0[0] &&
                  *reinterpret_cast<uint8_t**>(gauge.data() + 256) == tint1[0] &&
                  *reinterpret_cast<int32_t*>(gauge.data() + 232) == 60 &&
                  *reinterpret_cast<int32_t*>(gauge.data() + 236) == 1060 &&
                  gauge[2975] == 0xFF &&
                  *reinterpret_cast<uint8_t**>(gauge.data() + 0x1B0u + 224) == nullptr &&
                  gauge[2976] == 0,
              "hud_clip_fix caches P1 gauge children, min/max and tint byte without touching P2");
        fixture.animation_label_lookup = saved_animation_label;
        static int scissor_calls = 0;
        static int sx = 0, sy = 0, sw = 0, sh = 0;
        guitar::native_sprite_scissor_set = +[](int x, int y, int w, int h) -> intptr_t {
            sx = x, sy = y, sw = w, sh = h;
            return 1;
        };
        guitar::native_sprite_scissor_clip = +[](void*) -> intptr_t { return ++scissor_calls; };
        check(guitar::sprite_scissor_clip_hook(eff[1]) == 0 && scissor_calls == 0 &&
                  guitar::sprite_scissor_clip_hook(parent[0]) == 1 && scissor_calls == 1,
              "sprite_scissor_clip_hook skips missing child and falls back for unrelated parent");
        check(guitar::sprite_scissor_clip_hook(label[0]) == 1 && sx == 180 && sy == 662 && sw == 300 && sh == 28 &&
                  guitar::sprite_scissor_clip_hook(label[1]) == 1 && sx == 802 && sy == 662 && sw == 300 && sh == 28,
              "sprite_scissor_clip_hook applies per-player gauge scissor coordinates");
        fake_hud_root = 0;
        guitar::hud_clip_fix();
        check(guitar::gauge_clips[0][0] == nullptr && guitar::gauge_clips[0][1] == nullptr &&
                  guitar::gauge_clips[1][0] == nullptr && guitar::gauge_clips[1][1] == nullptr,
              "hud_clip_fix clears gauge_clips when fake_hud_root is 0");
        fixture.result_find_child = 0;

        {
            uintptr_t combo_records[36]{};
            combo_records[1] = reinterpret_cast<uintptr_t>(label[0]);
            combo_records[19] = reinterpret_cast<uintptr_t>(label[1]);
            const auto saved_combo_players = fixture.guitar_combo_players;
            const auto saved_result_set_offset = fixture.result_set_offset;
            fixture.guitar_combo_players = reinterpret_cast<uintptr_t>(combo_records);
            static void* moved_combo = nullptr;
            fixture.result_set_offset = reinterpret_cast<uintptr_t>(+[](void* node, float x, float y, float z) -> void {
                if (x == -1560.f && y == 0.f && z == 0.f) {
                    moved_combo = node;
                }
            });
            *reinterpret_cast<float*>(label[0]) = 1696.5f;
            *reinterpret_cast<float*>(label[1]) = 1696.5f;
            guitar::separate_split_combos(fixture);
            check(moved_combo == static_cast<void*>(label[0]) && *reinterpret_cast<float*>(label[1]) == 1696.5f,
                  "separate_split_combos moves only label[0] when P1 x matches");
            *reinterpret_cast<float*>(label[0]) = 136.5f;
            moved_combo = nullptr;
            guitar::separate_split_combos(fixture);
            check(moved_combo == nullptr, "separate_split_combos leaves label[0] in place when not offset");
            fixture.guitar_combo_players = saved_combo_players;
            fixture.result_set_offset = saved_result_set_offset;
        }

        uint8_t p_act[2]{1, 1};
        uint8_t opt_p2_act = 1, prev_silent = 0, prev_check = 0;
        fixture.player_active = reinterpret_cast<uintptr_t>(p_act);
        fixture.options_p2_active = reinterpret_cast<uintptr_t>(&opt_p2_act);
        fixture.options_preview_silent = reinterpret_cast<uintptr_t>(&prev_silent);
        fixture.options_preview_check = reinterpret_cast<uintptr_t>(&prev_check);
        cabinet = 1;
        machine = 3;
        {
            uint8_t* table[720]{};
            for (int i = 0; i < 2; ++i)
                for (int l = 0; l < 5; ++l)
                    table[i * 360 + 3 + l] = label[i];
            table[0] = label[0];
            table[1] = label[0];
            table[361] = label[1];
            static void* last_layout = nullptr;
            last_layout = nullptr;
            const auto saved_table = fixture.hit_effect_2d_table, saved_label = fixture.animation_label,
                       saved_age = fixture.hit_effect_2d_short_age;
            int32_t state[1440]{};
            static int hit_calls = 0;
            hit_calls = 0;
            for (int i = 0; i < 1440; ++i)
                state[i] = 7;
            fixture.hit_effect_2d_table = reinterpret_cast<uintptr_t>(table);
            fixture.animation_label = reinterpret_cast<uintptr_t>(+[](void*, const char* name) {
                if (std::strcmp(name, "open00") == 0)
                    ++hit_calls;
            });
            fixture.hit_effect_2d_short_age = reinterpret_cast<uintptr_t>(state + 9);
            InlineContext skin_ctx{};
            guitar::split_effect_skin(skin_ctx);
            check(!(skin_ctx.flags & 64), "Split effects select per-player texture banks");
            const auto saved_result_set_offset = fixture.result_set_offset;
            fixture.result_set_offset = reinterpret_cast<uintptr_t>(+[](void* node, float x, float y, float z) {
                if (x == 0.f && y == -47.f && z == 0.f)
                    last_layout = node;
            });
            auto hit = [&](bool admit, uint64_t r13, uint32_t mask, uint8_t open) {
                struct {
                    InlineContext c{};
                    uint8_t stack[0xD8]{};
                } h;
                h.stack[0xD0] = open;
                h.c.rax = 11;
                h.c.r13 = r13;
                h.c.r12 = mask;
                h.c.flags = 0x246;
                h.c.rbp = 0x12345678;
                guitar::admitted = admit;
                guitar::hit_dispatch(h.c);
                return h;
            };
            const auto p1 = hit(true, 0, 5, 0);
            check(hit_calls == 2 && state[0] == 1 && state[1] == 7 && state[2] == 1 && state[9] == 0 &&
                      state[11] == 0 && state[720] == 7 && !(p1.c.flags & 64) && last_layout == label[0],
                  "P1 chord hit lays out slot-0 nodes and updates only P1 hit state");
            hit_calls = 0;
            const auto open_hit = hit(true, 1, 1, 1);
            check(hit_calls == 5 && state[720] == 1 && state[724] == 1 && state[729] == 0 && state[733] == 0 &&
                      state[1] == 7 && !(open_hit.c.flags & 64) && last_layout == label[1],
                  "P2 open-lane hit lays out slot-1 node without touching P1 state");
            hit_calls = 0;
            const auto off = hit(false, 0, 5, 0);
            guitar::split_effect_skin(skin_ctx);
            check((skin_ctx.flags & 64) != 0, "Solo keeps the Arena effect textures");
            check(hit_calls == 0 && (off.c.flags & 64) && off.c.rbp == 11,
                  "Disabled hit leaves state untouched and sets flag");
            fixture.hit_effect_2d_table = saved_table;
            fixture.animation_label = saved_label;
            fixture.hit_effect_2d_short_age = saved_age;
            fixture.result_set_offset = saved_result_set_offset;
            guitar::admitted = true;
        }
        InlineContext opt_c{};
        opt_c.rax = 1;
        guitar::options_p2_slot(opt_c);
        check(opt_p2_act == 0, "options_p2_slot clears slot-1 active flag in 2P ARENA Guitar");
        guitar::admitted = false;
        opt_c.rax = 1;
        guitar::options_p2_slot(opt_c);
        check(opt_p2_act == 1, "options_p2_slot preserves slot-1 flag when 2P is not admitted");
        guitar::admitted = true;

        InlineContext pan_c{};
        pan_c.ip = reinterpret_cast<uintptr_t>(at(fixture.guitar_audio_pan_checks[0].address)) +
                   fixture.guitar_audio_pan_checks[0].signature.length;
        pan_c.rax = 3;
        guitar::audio_pan_check(pan_c);
        check(pan_c.rax == 0, "runtime audio_pan_check sets RAX=0 when 2P GF active");
        prev_silent = 1;
        guitar::audio_pan_check(pan_c);
        check(pan_c.rax == 3, "runtime audio_pan_check preserves entry_machine during silent preview");
        prev_silent = 0;
        p_act[1] = 0;
        p2 = 0;
        guitar::audio_pan_check(pan_c);
        check(pan_c.rax == 3, "runtime audio_pan_check preserves entry_machine in solo play");
        pan_c.ip = reinterpret_cast<uintptr_t>(at(fixture.guitar_audio_pan_checks[18].address)) +
                   fixture.guitar_audio_pan_checks[18].signature.length;
        guitar::audio_pan_check(pan_c);
        check(pan_c.rax == 0, "init audio_pan_check sets RAX=0 when 2P GF config is enabled");
        guitar::admitted = false;
        fixture.options_p2_active = 0;
        fixture.options_preview_silent = 0;
        fixture.options_preview_check = 0;

        check(!guitar::plan_option_enabled(0, false, false, 0, 0, 0, 0) &&
                  !guitar::plan_option_enabled(1, false, false, 1, 1, 1, 1) &&
                  !guitar::plan_option_enabled(3, false, false, 0, 0, 0, 0) &&
                  !guitar::plan_option_enabled(4, false, false, 0, 0, 0, 0) &&
                  !guitar::plan_option_enabled(5, false, false, 0, 1, 1, 1) &&
                  guitar::plan_option_enabled(6, false, false, 0, 0, 0, 0) &&
                  !guitar::plan_option_enabled(2, true, false, 1, 1, 1, 1),
              "plan_option_enabled blocks zero-credit non-cancel options, PASELI without check-in, and unknown IDs");
        check(guitar::plan_option_enabled(0, false, false, 0, 1, 0, 0) &&
                  guitar::plan_option_enabled(3, false, false, 0, 0, 1, 0) &&
                  guitar::plan_option_enabled(4, false, false, 0, 0, 0, 1) &&
                  guitar::plan_option_enabled(5, false, false, 1, 0, 0, 0),
              "plan_option_enabled enables coin-funded Light/Standard/PFree options in 1P");
        check(guitar::plan_option_enabled(0, true, true, 0, 0, 0, 0) &&
                  guitar::plan_option_enabled(1, true, true, 0, 0, 0, 0) &&
                  guitar::plan_option_enabled(5, true, true, 1, 0, 0, 0) &&
                  guitar::plan_option_enabled(6, true, true, 0, 0, 0, 0) &&
                  !guitar::plan_option_enabled(3, true, true, 1, 1, 1, 1) &&
                  !guitar::plan_option_enabled(4, true, true, 1, 1, 1, 1),
              "plan_option_enabled enables PASELI on check-in and blocks PFree 10m/15m in multiplayer");
    }
    config = saved_config;
    target::selected = saved_profile;
    game = saved_game;
}
