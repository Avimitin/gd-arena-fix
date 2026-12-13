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
            gd_entry_count_probe(at(p.entry_count_begin));
            const bool two = instrument == 1 && (machine == 1 || (hooked && machine == 3));
            check(memory<uint32_t>(count) == (two ? 2u : 1u), "native entry computed the expected local slot count");
        }
    end = saved;
    FlushInstructionCache(GetCurrentProcess(), &end, 1);
    puts(hooked ? "PASS: native ARENA Guitar entry offers two slots, drum remains one"
                : "PASS: unmodified native ARENA Guitar entry offers one slot");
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
    p2 = layout = 0;
    if (hooked)
        puts("PASS: P2 active selects native split origins and perspective, solo and drum unaffected");
}

static void guitar_two_player_test() {
    using namespace gd;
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
    config.guitar_two_player = true;
    guitar::configure(hooks);
    check(hooks.size() == 4 && hooks[0].site == &fixture.entry_single_store, "entry and layout hooks even at 60 Hz");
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
                    hooks[0].handler(c);
                    check(single == expected.rcx && !memcmp(&expected, &c, sizeof(c)),
                          "only ARENA Guitar can expand and all other registers survive");
                }
    config = saved_config;
    target::selected = saved_profile;
    game = saved_game;
}
