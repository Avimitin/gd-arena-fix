#pragma once
#include "inline_hook.h"
#include "mod.h"
#include <atomic>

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
    unsigned previous = 0;
    double join_until = 0;
    bool ready = false;
    bool sample(ButtonReader rd, bool title, double now, unsigned& mask) {
        constexpr Button btns[]{Red, Green, Blue, Yellow, Pink, PickUp, PickDown, Start, WailUp, WailDown};
        unsigned raw = mask = 0;
        for (unsigned i = 0; i < std::size(btns); ++i) {
            bool dn = false;
            if (!rd || rd(btns[i], &dn, nullptr) != 0)
                return *this = {}, false;
            raw |= unsigned(dn) << i;
        }
        const unsigned edge = ready ? raw & ~previous : 0;
        ready = true, previous = raw, (void)(title && (edge & 0x80) && (join_until = now + 5));
        return mask = (raw & 0x7f) | ((edge & 0x60) ? 0x80 : 0), true;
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
    bool consume_join(double now) {
        return std::exchange(join_until, 0.0) > now && ready;
    }
};
inline PlayerInput player;
inline bool hud_ready = false, admitted = false, second_login = false, second_options = false, options_open = false;
inline constexpr auto p2_controls = [](bool settings = false) {
    return config.guitar_two_player && admitted && (second_login || (settings && second_options));
};
inline constexpr auto input_tail = +[](InlineContext& c) {
    const auto& p = target::get();
    c.rsi += target::layout::guitar_input_stride, c.cmp32(uint32_t(c.rbp), 1);
    if (c.rbp != 1 || memory<uint32_t>(p.cabinet_instrument) != 1 || memory<uint32_t>(p.entry_machine) != 3)
        return;
    const auto att = memory<uint32_t>(p.attract_state);
    unsigned mask = 0;
    const bool bef = player.ready, title = att >= 0x16 && att <= 0x1c;
    const double until = player.join_until;
    (void)(title && !(second_login = false)), player.sample(reader.load(), title && hud_ready, seconds(), mask);
    (void)(bef != player.ready && (log("Guitar P2 SDK input %s", player.ready ? "ready" : "unavailable"), 1));
    if (player.join_until > until) {
        log("Guitar P2 requested entry");
        auto show = toast.load();
        (void)(show && show(0, "Guitar P2 ready. Start now for two players (2 credits)."));
    }
    const bool act = admitted && !title && player.ready;
    mask = act ? mask : 0;
    if (admitted && options_open) {
        auto &held = memory<unsigned>(p.p1_instrument_input),
             &pr = memory<unsigned>(p.p1_instrument_input + target::layout::navigation::instrument_presses);
        second_options ? (void)(held = mask & 16, pr = (mask & *reinterpret_cast<unsigned*>(c.rsi)) & 16)
                       : (void)(mask = held & 16);
    }
    const auto t = act ? player.tilt(axes.load()) : std::array<int, 3>{-3023, 0, 0};
    for (unsigned i = 0; i < 3; ++i)
        memory<int>(p.guitar_p2_tilt + i * 4) = t[i];
    mask |= t[1] / 50 < -34 ? 0x8000 : 0, (void)((mask & 0x80) && (*reinterpret_cast<unsigned*>(c.rsi) |= 0x80));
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
    const auto a = target::get().guitar_options;
    editor.finish(memory<OptionEditor::Block>(a),
                  memory<OptionEditor::Block>(a + target::layout::guitar_options_stride), commit),
        options_open = second_options = false;
};
inline constexpr auto open_options = +[](InlineContext& c) {
    c.rdx = 8;
    const auto& p = target::get();
    (void)(admitted && !options_open && c.rbp == 1 && c.rdi && memory<uintptr_t>(p.selection_owner) == c.rdi &&
           *reinterpret_cast<unsigned*>(c.rdi + target::layout::selection::p2_active) &&
           (second_options = true,
            editor.begin(memory<OptionEditor::Block>(p.guitar_options),
                         memory<OptionEditor::Block>(p.guitar_options + target::layout::guitar_options_stride)),
            1));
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
    second_login = false;
    const int bef = admitted && owner && *reinterpret_cast<unsigned*>(owner + selection::p2_active) ? st() : 0;
    if (bef < 1 || bef > 10)
        return end_options(true), native_menu();
    (void)(bef != 10 && (end_options(true), 1));
    const int res = native_menu(), aft = st();
    if (aft == 10 && bef != 10) {
        options_open = true, log("Guitar settings opened for P%u", second_options ? 2u : 1u);
        auto show = toast.load();
        (void)(show && show(0, second_options ? "Guitar P2 settings" : "Guitar P1 settings"));
    }
    return (void)(aft != 10 && (end_options(bef == 10), 1)), res;
}
inline constexpr auto login_dispatch = +[](InlineContext& c) {
    const unsigned stp = *reinterpret_cast<uint8_t*>(c.r14);
    c.rax = stp * 3;
    if (!admitted || c.rbx != 1)
        return;
    const auto& p = target::get();
    const auto first = *reinterpret_cast<uint8_t*>(c.r14 - target::layout::login::player_stride);
    const bool card = memory<int>(p.card_slots) == 5 || memory<int>(p.card_slots + p.card_slot_stride) == 5;
    if (stp == 0 && first < 15 && (card || (first >= 3 && first <= 9)))
        return (void)(c.ip = reinterpret_cast<uintptr_t>(at(p.guitar_login_next)));
    if (!second_login && first == 15 && stp < 15 && card) {
        second_login = true;
        auto show = toast.load();
        (void)(show && show(0, "Player 2 sign-in. Use the second guitar."));
    }
    (void)(stp >= 15 && !(second_login = false));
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
    const auto& p = target::get();
    auto& sng = memory<uint8_t>(p.entry_single_flag);
    const auto mch = memory<uint32_t>(p.entry_machine);
    const auto inst = memory<uint8_t>(p.entry_session + target::layout::entry_instrument);
    const bool exp = player.consume_join(seconds()) && hud_ready && mch == 3 && inst == 1 && sng == 0 && c.rcx == 1 &&
                     c.rax == reinterpret_cast<uintptr_t>(at(p.entry_session));
    admitted = exp, second_login = false, sng = uint8_t(c.rcx = exp ? 0 : c.rcx);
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
inline void configure(std::vector<InlineHook>& hooks) {
    if (!config.guitar_two_player)
        return;
    const auto& p = target::get();
    const target::Site* const sites[]{&p.entry_single_store,   &p.guitar_open_options,      &p.guitar_login_dispatch,
                                      &p.guitar_layout_init,   &p.guitar_lane_back,         &p.guitar_lane_front,
                                      &p.guitar_input_tail,    &p.guitar_skin_init,         &p.guitar_mix_store,
                                      &p.guitar_hud_init,      &p.guitar_hud_ready,         &p.guitar_result_asset,
                                      &p.guitar_result_panels, &p.guitar_result_preference, &p.guitar_result_lookup};
    const InlineHandler fns[]{entry_store,     open_options, login_dispatch, layout_init,    lane_pass<false>,
                              lane_pass<true>, input_tail,   skin_init,      system_mix,     hud_init,
                              lane_pass<true>, result_asset, result_version, result_version, result_lookup};
    for (size_t i = 0; i < std::size(sites); ++i)
        hooks.push_back({sites[i], fns[i]});
    bind_sites(hooks, p.guitar_card_readers, card_readers), bind_sites(hooks, p.guitar_style, initial_option),
        bind_sites(hooks, p.guitar_hud_checks, lane_pass<false>), bind_sites(hooks, p.guitar_common_load, common_load);
}
} // namespace gd::guitar
