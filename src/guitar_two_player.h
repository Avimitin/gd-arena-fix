#pragma once
#include "guitar_input.h"
#include "mod.h"

namespace gd::guitar {
// The editor and its independently updated preview both address slot zero.
// Keep that view until the panel closes. Only the 64 gameplay options
// participate. Profile IDs, cards and score data stay in their own slots.
struct OptionEditor {
    using Block = std::array<uint8_t, target::layout::guitar_option_bytes>;
    Block original{};
    bool editing = false;
    void begin(Block& one, const Block& two) {
        if (editing)
            return;
        original = one;
        one = two;
        editing = true;
    }
    void finish(Block& one, Block& two, bool commit) {
        if (!editing)
            return;
        if (commit)
            two = one;
        one = original;
        editing = false;
    }
};
inline OptionEditor editor;
inline void end_options(bool commit) {
    const auto a = target::get().guitar_options;
    if (editor.editing)
        editor.finish(memory<OptionEditor::Block>(a),
                      memory<OptionEditor::Block>(a + target::layout::guitar_options_stride), commit);
    options_open = second_options = false;
}
// At the native request for the settings panel, EBP still identifies the
// player who triggered it. Ordinary pink + pick confirmations never enter here.
inline void open_options(InlineContext& c) {
    c.rdx = 8; // displaced MOV EDX,8
    const auto& p = target::get();
    if (!admitted || options_open || c.rbp != 1 || !c.rdi || memory<uintptr_t>(p.selection_owner) != c.rdi ||
        !*reinterpret_cast<unsigned*>(c.rdi + target::layout::selection::p2_active))
        return;
    second_options = true;
    editor.begin(memory<OptionEditor::Block>(p.guitar_options),
                 memory<OptionEditor::Block>(p.guitar_options + target::layout::guitar_options_stride));
}
inline int (*native_menu)();
inline int song_menu() {
    using namespace target::layout;
    const auto& p = target::get();
    auto* owner = memory<uint8_t*>(p.selection_owner);
    auto state = [&] {
        if (!owner || memory<uint8_t*>(p.selection_owner) != owner ||
            *reinterpret_cast<int*>(owner + selection::stage) != 7 ||
            *reinterpret_cast<int*>(owner + selection::input_mode) != 2)
            return 0;
        auto* controller = *reinterpret_cast<uint8_t**>(owner + target::layout::navigation::touch_controller);
        return controller ? *reinterpret_cast<int*>(controller + target::layout::navigation::touch_state) : 0;
    };
    second_login = false;
    const int before = admitted && owner && *reinterpret_cast<unsigned*>(owner + selection::p2_active) ? state() : 0;
    if (before < 1 || before > 10) {
        end_options(true);
        return native_menu();
    }
    if (before != 10)
        end_options(true);
    const int result = native_menu();
    const int after = state();
    if (after == 10 && before != 10) {
        options_open = true;
        log("Guitar settings opened for P%u", second_options ? 2u : 1u);
        if (auto show = toast.load())
            show(0, second_options ? "Guitar P2 settings" : "Guitar P1 settings");
    }
    if (after != 10)
        end_options(before == 10);
    return result;
}
// Both ARENA players share a touch panel. A second card can already be
// present on the second slot, but its UI must wait for P1 to finish.
inline void login_dispatch(InlineContext& c) {
    using namespace target::layout::login;
    const unsigned step = *reinterpret_cast<uint8_t*>(c.r14);
    c.rax = step * 3;
    if (!admitted || c.rbx != 1)
        return;
    const auto& p = target::get();
    const auto first = *reinterpret_cast<uint8_t*>(c.r14 - player_stride);
    const bool has_card = memory<int>(p.card_slots) == 5 || memory<int>(p.card_slots + p.card_slot_stride) == 5;
    // Step 15 waits for the partner. Waiting for the terminal step here
    // would prevent P2 from joining until the native countdown expired.
    if (step == 0 && first < 15 && (has_card || (first >= 3 && first <= 9))) {
        c.ip = reinterpret_cast<uintptr_t>(at(p.guitar_login_next));
        return;
    }
    if (!second_login && first == 15 && step < 15 && has_card) {
        second_login = true;
        if (auto show = toast.load())
            show(0, "Player 2 sign-in. Use the second guitar.");
    }
    if (step >= 15)
        second_login = false;
}
// ARENA commits the shared style, starting speed and first lane choice
// through a P1-only call. The next stage checks both players' saved styles.
// Mirror just these initial choices. Later edits are player-specific.
inline void initial_option(InlineContext& c) {
    const auto& p = target::get();
    const auto set = reinterpret_cast<void (*)(int, int, int)>(at(p.guitar_option_set));
    set(int(c.rcx), int(c.rdx), int(c.r8));
    if (admitted && c.rcx == 0 && memory<uint32_t>(p.cabinet_instrument) == 1 &&
        memory<uint32_t>(p.entry_machine) == 3) {
        set(1, int(c.rdx), int(c.r8));
        log("Guitar P2 shared initial option %u = %u", unsigned(c.rdx), unsigned(c.r8));
    }
}
// This Guitar-only check runs at boot, before the title screen. Preserve
// the native two-unit initialization before ARENA reduces the reader count.
inline void card_readers(InlineContext& c) {
    const auto model = *reinterpret_cast<const uint32_t*>(c.rcx + 0x10);
    const bool dual = model == 0x4000 && memory<uint32_t>(target::get().entry_instrument_source) == 1;
    c.cmp32(dual ? 0 : model, 0x4000);
    if (dual)
        log("Guitar P2 initializing two native card reader slots");
}
inline void entry_store(InlineContext& c) {
    end_options(false);
    const auto& p = target::get();
    auto& single = memory<uint8_t>(p.entry_single_flag);
    const auto machine = memory<uint32_t>(p.entry_machine);
    const auto instrument = memory<uint8_t>(p.entry_session + target::layout::entry_instrument);
    // The native CMOVBE sets CL for cabinet types 2 and 3. Restore the
    // previous zero only for ARENA Guitar. Preserve an existing restriction.
    const bool join = player.consume_join(seconds());
    const bool expand = join && hud_ready && machine == 3 && instrument == 1 && single == 0 && c.rcx == 1 &&
                        c.rax == reinterpret_cast<uintptr_t>(at(p.entry_session));
    admitted = expand;
    second_login = false;
    if (expand)
        c.rcx = 0;
    // Replay MOV [single], CL. The following native TEST CL uses the same
    // value to select the slot count before either player's initialization.
    single = static_cast<uint8_t>(c.rcx);
    log("Experimental Guitar 2P: machine %u, instrument %u, single flag %u, expanded %u", machine, unsigned(instrument),
        unsigned(single), unsigned(expand));
}
// The native setup has just copied both active bits. Choose the shared
// gameplay layout before building the lane scenery, HUD and projection.
// Native setup restores the solo layout on the next ARENA initialization.
inline void layout_init(InlineContext& c) {
    end_options(true);
    auto* state = reinterpret_cast<uint8_t*>(c.r9);
    state[target::layout::play_reset] = 0; // displaced MOV [R9+8C],0
    auto* layout = state + target::layout::play_layout;
    const auto& p = target::get();
    if (layout == at(p.guitar_layout) && *layout == 1 && layout[target::layout::guitar_p2_from_layout] &&
        memory<uint32_t>(p.entry_machine) == 3 && memory<uint32_t>(p.cabinet_instrument) == 1) {
        *layout = 0;
        log("Experimental Guitar 2P: P2 active, selecting native split gameplay layout");
    }
}
// The ARENA compositor ignores the layout byte for the actual lane art.
// Route the two native lane passes through the same split layout as the notes.
template <bool front> inline void lane_pass(InlineContext& c) {
    const auto& p = target::get();
    const auto* version = reinterpret_cast<const uint8_t*>(front ? c.rdx : c.rcx);
    const auto machine = *reinterpret_cast<const uint32_t*>(version + 0x10);
    const bool split = machine == 0x4000 && memory<uint32_t>(p.cabinet_instrument) == 1 &&
                       memory<uint8_t>(p.guitar_layout) == 0 &&
                       memory<uint8_t>(p.guitar_layout + target::layout::guitar_p2_from_layout);
    // The next instruction is JNE to the original two-player renderer.
    c.cmp32(split ? 0 : machine, 0x4000);
}
inline void common_load(InlineContext& c) {
    const auto& p = target::get();
    auto load = reinterpret_cast<int (*)(int, const char*)>(at(p.guitar_register));
    c.rax = unsigned(load(int(c.rcx), reinterpret_cast<const char*>(c.rdx)));
    if (memory<uint32_t>(p.cabinet_instrument) == 1) {
        auto slot = load(int(c.rcx), "game_common_10");
        hud_ready = slot >= 0 && slot < 128 && c.rax < 128;
        log("Guitar P2 HUD slot %d (live %u), ready %u", slot, unsigned(c.rax), unsigned(hud_ready));
    }
}
inline void hud_init(InlineContext& c) {
    const auto& p = target::get();
    const auto machine = memory<uint32_t>(p.entry_machine);
    const bool split = machine == 3 && memory<uint32_t>(p.cabinet_instrument) == 1 &&
                       memory<uint8_t>(p.guitar_layout) == 0 &&
                       memory<uint8_t>(p.guitar_layout + target::layout::guitar_p2_from_layout);
    *reinterpret_cast<uint64_t*>(c.native_rsp() + 0x50) = c.rdi;
    if (split)
        c.cmp32(0, 3);
}
inline void skin_init(InlineContext& c) {
    using namespace target::layout;
    auto* state = reinterpret_cast<uint8_t*>(c.rax);
    state[guitar_skin] = 0;
    if (state[play_layout + guitar_p2_from_layout] && !state[play_layout] &&
        memory<unsigned>(target::get().cabinet_instrument) == 1) {
        log("Guitar P2 skin %u, using ARENA default", unsigned(state[guitar_skin + guitar_skin_stride]));
        state[guitar_skin + guitar_skin_stride] = 0;
    }
}
// Only the current song's native slot flags decide the result layout. A
// pending join or a previous two-player stage must not affect a solo result.
inline bool split_result() {
    if (!config.guitar_two_player)
        return false;
    const auto& p = target::get();
    return memory<unsigned>(p.cabinet_instrument) == 1 && memory<unsigned>(p.entry_machine) == 3 &&
           !memory<uint8_t>(p.guitar_layout) && memory<uint8_t>(p.player_active) &&
           memory<uint8_t>(p.player_active + 1);
}
inline void result_asset(InlineContext& c) {
    const auto& p = target::get();
    // gdg_top03 in game_common_10 owns both 00-gdg_result and 01-gdg_result.
    c.rcx = reinterpret_cast<uintptr_t>(at(split_result() ? p.guitar_result_common : p.guitar_result_live));
}
inline void result_version(InlineContext& c) {
    const auto model = *reinterpret_cast<const uint32_t*>(c.rcx + 0x10);
    c.cmp32(split_result() ? 0 : model, 0x4000);
}
// The shared layout has a skill color sprite, but ARENA loads only the
// LIVE texture series. Bind that series to the common node, preserving the
// native per-player color index, positioning and animation.
inline void* result_skill_color(void* parent, const char* name) {
    const auto& p = target::get();
    auto find = reinterpret_cast<void* (*)(void*, const char*)>(at(p.result_find_child));
    auto set_texture = reinterpret_cast<void (*)(void*, const char*)>(at(p.result_set_texture));
    auto* node = find(parent, name);
    if (node)
        set_texture(node, "gdg_live_nr_skl_cl_00.png");
    return node;
}
// game_common_10 builds the total-skill background from four rotated
// quarters. The ARENA atlas supplies a complete disc under the same name.
// Keep the unrotated layer, leaving the separate animated gauge intact.
inline void adjust_skill_disc(void* parent, void* (*find)(void*, const char*)) {
    using namespace target::layout;
    const auto& p = target::get();
    constexpr auto disc = "gdg_nr_t_skl02.png";
    auto link = [](void* node, size_t offset) {
        return *reinterpret_cast<void**>(static_cast<uint8_t*>(node) + offset);
    };
    std::array<void*, 4> layers{};
    auto* node = find(parent, disc);
    for (size_t i = 0; i < layers.size(); ++i) {
        if (!node || find(node, disc) != node)
            return;
        auto* layer = link(node, track);
        if (!layer || bool(link(layer, track_rotation)) != (i != 0))
            return;
        layers[i] = node;
        node = link(node, sibling);
    }
    auto scale = reinterpret_cast<void (*)(void*, float, float)>(at(p.result_set_scale));
    auto offset = reinterpret_cast<void (*)(void*, float, float, float)>(at(p.result_set_offset));
    auto visible = reinterpret_cast<void (*)(void*, bool)>(at(p.result_set_visible));
    // LIVE scales the disc to 128% and the gauge to 67%. The common
    // gauge stays at 100%. Its corner anchor (0.5682%, 99.4318%) is
    // evaluated against the loaded 266px texture, even in the old layout.
    constexpr float zoom = 1.28f / 0.67f;
    constexpr float shift = (0.5f - 0.005682f) * 266.f * zoom;
    scale(layers[0], zoom, zoom);
    offset(layers[0], -shift, shift, 0.f);
    for (size_t i = 1; i < layers.size(); ++i)
        visible(layers[i], false);
}
inline void* result_skill_digit(void* parent, const char* name) {
    auto find = reinterpret_cast<void* (*)(void*, const char*)>(at(target::get().result_find_child));
    adjust_skill_disc(parent, find);
    return find(parent, name);
}
// This lookup thunk is local to regular result initialization. The common
// layout uses the same sprites without ARENA's "live_" prefix. A missed
// judgment lookup leaves all six rows showing frame zero (Perfect).
inline void result_lookup(InlineContext& c) {
    c.ip = reinterpret_cast<uintptr_t>(at(target::get().result_find_child));
    if (!c.rdx || !split_result())
        return;
    static constexpr struct {
        std::string_view live;
        const char* common;
    } names[] = {
        {"gdg_live_nr_hantei00.png", "gdg_nr_hantei00.png"},   {"gdg_live_nr_cmd00.png", "gdg_nr_cmd00.png"},
        {"gdg_live_nr_cmd10.png", "gdg_nr_cmd10.png"},         {"gdg_live_nr_cmd20.png", "gdg_nr_cmd20.png"},
        {"gdg_live_nr_cmd30.png", "gdg_nr_cmd30.png"},         {"gdg_live_nr_cmd40.png", "gdg_nr_cmd40.png"},
        {"gdg_live_info_stage00.png", "gdg_info_stage00.png"}, {"gdg_live_nr_backwh.png", "gdg_nr_backwh.png"},
    };
    const std::string_view name(reinterpret_cast<const char*>(c.rdx));
    if (name == "rs00-com_num01c_00.png") {
        c.ip = reinterpret_cast<uintptr_t>(result_skill_digit);
        return;
    }
    if (name == "00-gdg_live_nr_skl_cl_00.png") {
        c.rdx = reinterpret_cast<uintptr_t>("00-gdg_nr_skl_cl_00.png");
        c.ip = reinterpret_cast<uintptr_t>(result_skill_color);
        return;
    }
    for (const auto& entry : names)
        if (entry.live == name) {
            c.rdx = reinterpret_cast<uintptr_t>(entry.common);
            return;
        }
}
// The three system music packs lack the Guitar+Bass stem d__k. Use
// their standard Guitar menu mix d_bk. Leave every playable chart intact.
inline void system_mix(InlineContext& c) {
    const auto& p = target::get();
    if (c.rsi == 2 && c.rdi == 8 && c.rbx >= 6011 && c.rbx <= 6013 && memory<uint32_t>(p.cabinet_instrument) == 1 &&
        memory<uint32_t>(p.entry_machine) == 3)
        c.rdi = 9;
    memory<uint32_t>(p.guitar_mix) = uint32_t(c.rdi);
}
inline void configure(std::vector<InlineHook>& hooks) {
    if (!config.guitar_two_player)
        return;
    const auto& p = target::get();
    hooks.push_back({&p.entry_single_store, entry_store});
    hooks.push_back({&p.guitar_open_options, open_options});
    hooks.push_back({&p.guitar_login_dispatch, login_dispatch});
    for (const auto& site : p.guitar_card_readers)
        hooks.push_back({&site, card_readers});
    for (const auto& site : p.guitar_style)
        hooks.push_back({&site, initial_option});
    hooks.push_back({&p.guitar_layout_init, layout_init});
    hooks.push_back({&p.guitar_lane_back, lane_pass<false>});
    hooks.push_back({&p.guitar_lane_front, lane_pass<true>});
    hooks.push_back({&p.guitar_input_tail, input_tail});
    hooks.push_back({&p.guitar_skin_init, skin_init});
    hooks.push_back({&p.guitar_mix_store, system_mix});
    hooks.push_back({&p.guitar_hud_init, hud_init});
    hooks.push_back({&p.guitar_hud_ready, lane_pass<true>});
    hooks.push_back({&p.guitar_result_asset, result_asset});
    hooks.push_back({&p.guitar_result_panels, result_version});
    hooks.push_back({&p.guitar_result_preference, result_version});
    hooks.push_back({&p.guitar_result_lookup, result_lookup});
    for (const auto& site : p.guitar_hud_checks)
        hooks.push_back({&site, lane_pass<false>});
    for (const auto& site : p.guitar_common_load)
        hooks.push_back({&site, common_load});
}
} // namespace gd::guitar
