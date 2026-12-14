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
            guitar::player = {0, seconds() + 5, true};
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
    check(sample.sample(read, true, 1, mask) && !sample.consume_join(1), "held Start on connect cannot enroll P2");
    down = 0;
    sample.sample(read, true, 2, mask);
    down = 1ull << Start;
    sample.sample(read, false, 3, mask);
    check(!sample.consume_join(3), "joining only from title");
    down = 0;
    sample.sample(read, true, 4, mask);
    down = 1ull << Start;
    sample.sample(read, true, 5, mask);
    check(sample.consume_join(6) && !sample.consume_join(6), "explicit join is single use");
    down = 0;
    sample.sample(read, true, 7, mask);
    down = 1ull << Start;
    sample.sample(read, true, 8, mask);
    check(!sample.consume_join(14), "stale P2 Start expires");
    for (unsigned frets = 0; frets < 32; ++frets) {
        down = uint64_t(frets) << Red;
        sample.sample(read, false, 15, mask);
        check(mask == frets, "P2 independent fret combinations including open");
        for (auto direction : {PickUp, PickDown}) {
            down = (uint64_t(frets) << Red) | (1ull << direction);
            sample.sample(read, false, 16, mask);
            check(mask == (frets | 0x80u | (direction == PickUp ? 32u : 64u)), "pick edge and direction");
            sample.sample(read, false, 17, mask);
            check(!(mask & 128), "held pick does not repeat");
        }
    }
    down = 1ull << WailUp;
    sample.sample(read, false, 17, mask);
    check(sample.tilt(nullptr) == std::array<int, 3>{0, -3023, 0}, "P2 digital wail up");
    down = 1ull << WailDown;
    sample.sample(read, false, 17, mask);
    check(sample.tilt(nullptr) == std::array<int, 3>{-3023, 3024, 0}, "P2 digital wail down");
    down = 0;
    sample.sample(read, false, 17, mask);
    check(sample.tilt([](uint32_t id, float* a) {
        *a = float(id - 4) * 0.5f;
        return 0;
    }) == std::array<int, 3>{-3023, 0, 3024},
          "P2 analog wail uses the second guitar's X/Y/Z axes");
    check(!sample.sample(nullptr, true, 18, mask) && !mask && !sample.ready, "SDK loss clears the controller");
    down = 0;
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
    fixture.entry_machine = reinterpret_cast<uintptr_t>(&machine);
    fixture.entry_session = reinterpret_cast<uintptr_t>(&instrument) - target::layout::entry_instrument;
    fixture.entry_single_flag = reinterpret_cast<uintptr_t>(&single);
    target::selected = &fixture;
    config = {};
    std::vector<InlineHook> hooks;
    guitar::configure(hooks);
    check(hooks.empty(), "Guitar P2 defaults off");
    guitar::admitted = guitar::second_login = guitar::second_options = true;
    check(!guitar::p2_controls() && !guitar::p2_controls(true) && !guitar::split_result(),
          "disabled two-player mode ignores stale P2 login, settings and result state");
    config.guitar_two_player = true;
    check(guitar::p2_controls(), "second player can use login controls after joining");
    guitar::second_login = false;
    check(!guitar::p2_controls() && guitar::p2_controls(true), "P2 settings only change controls in the editor");
    guitar::admitted = false;
    check(!guitar::p2_controls(true), "solo controls stay with P1");
    guitar::second_options = false;
    guitar::configure(hooks);
    check(hooks.size() == 28 && hooks[0].site == &fixture.entry_single_store, "entry and layout hooks even at 60 Hz");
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
                    guitar::player = {0, seconds() + 5, true};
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
    check(single == 1 && !guitar::admitted, "solo entry preserved without explicit P2 request");
    single = 0;
    guitar::hud_ready = false;
    guitar::player = {0, seconds() + 5, true};
    guitar::entry_store(solo);
    check(single == 1 && !guitar::admitted, "missing split HUD prevents P2 entry");
    uint32_t mix = 0, cabinet = 1;
    fixture.cabinet_instrument = reinterpret_cast<uintptr_t>(&cabinet);
    fixture.guitar_mix = reinterpret_cast<uintptr_t>(&mix);
    {
        uint32_t title = 0x16;
        int tilt[3]{};
        unsigned inputs[10]{};
        fixture.attract_state = reinterpret_cast<uintptr_t>(&title);
        fixture.p1_instrument_input = reinterpret_cast<uintptr_t>(inputs);
        fixture.guitar_p2_tilt = reinterpret_cast<uintptr_t>(tilt);
        guitar::hud_ready = true;
        guitar::player = {};
        guitar::reader.store(guitar_test::read);
        auto poll = [&](unsigned button) {
            guitar_test::down = uint64_t{1} << button;
            InlineContext c{};
            c.rbp = 1;
            c.rsi = reinterpret_cast<uintptr_t>(&inputs[1]);
            guitar::input_tail(c);
            check(c.rsi == reinterpret_cast<uintptr_t>(&inputs[6]) && c.ip == fixture.guitar_input_fold,
                  "P2 follows the native second record");
            return c.rdi;
        };
        check(!poll(guitar::Red) && !poll(guitar::Start) && guitar::player.consume_join(seconds()),
              "title arms P2 without sending P2 frets");
        title = 0;
        check(!poll(guitar::Green), "P2 cannot play on a solo entry");
        guitar::admitted = true;
        check(poll(guitar::PickUp) == 0xa0 && poll(guitar::PickDown) == 0xc0 && (inputs[6] & 128),
              "opposite picks on adjacent polls both reach judgment");
        inputs[0] = 1;
        guitar::options_open = true;
        check(!poll(guitar::Red) && inputs[0] == 1, "ignore P2 frets in P1 editor");
        inputs[0] = 16;
        check(poll(guitar::Red) == 16, "P1 editor shares only close confirmation");
        guitar::second_options = true;
        inputs[6] = ~0u;
        check(poll(guitar::Green) == 2 && !inputs[0], "ignore P1 frets in P2 editor");
        check(poll(guitar::Pink) == 16 && inputs[0] == 16 && inputs[3] == 16, "P2 editor shares close confirmation");
        guitar::end_options(false);
        guitar::disconnect();
        check(!poll(guitar::Red) && !guitar::player.ready, "SDK loss releases P2 during a song");
        guitar_test::down = 0;
        guitar::admitted = guitar::hud_ready = false;
    }
    std::vector<uint8_t> dispatch(target::layout::login::player_stride + 1);
    int readers[64]{};
    fixture.card_slots = reinterpret_cast<uintptr_t>(readers);
    guitar::admitted = true;
    auto tick = [&](uint8_t first, uint8_t second) {
        dispatch.front() = first;
        dispatch.back() = second;
        InlineContext c{};
        c.r14 = reinterpret_cast<uintptr_t>(&dispatch.back());
        c.rbx = 1;
        guitar::login_dispatch(c);
        check(c.rax == second * 3u, "replay login dispatch lookup");
        return c.ip == fixture.guitar_login_next;
    };
    check(!tick(0, 0), "guest login unchanged");
    readers[0] = readers[32] = 5;
    check(tick(8, 0) && tick(14, 0) && !guitar::second_login, "P2 waits through P1 PIN and payment");
    check(!tick(15, 0) && guitar::second_login && !tick(15, 8), "waiting partner yields to P2 login");
    check(!tick(15, 15) && !guitar::second_login, "release P2 at end of login");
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
    config = saved_config;
    target::selected = saved_profile;
    game = saved_game;
}
