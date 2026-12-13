#pragma once
#include "inline_hook.h"
#include "mod.h"

namespace gd::guitar {
inline void entry_store(InlineContext& c) {
    const auto& p = target::get();
    auto& single = memory<uint8_t>(p.entry_single_flag);
    const auto machine = memory<uint32_t>(p.entry_machine);
    const auto instrument = memory<uint8_t>(p.entry_session + target::layout::entry_instrument);
    // The native CMOVBE sets CL for cabinet types 2 and 3. Restore the
    // previous zero only for ARENA Guitar. Preserve an existing restriction.
    const bool expand = machine == 3 && instrument == 1 && single == 0 && c.rcx == 1 &&
                        c.rax == reinterpret_cast<uintptr_t>(at(p.entry_session));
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
inline void configure(std::vector<InlineHook>& hooks) {
    if (!config.guitar_two_player)
        return;
    const auto& p = target::get();
    hooks.push_back({&p.entry_single_store, entry_store});
    hooks.push_back({&p.guitar_layout_init, layout_init});
    hooks.push_back({&p.guitar_lane_back, lane_pass<false>});
    hooks.push_back({&p.guitar_lane_front, lane_pass<true>});
}
} // namespace gd::guitar
