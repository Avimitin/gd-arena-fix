#pragma once
#include "mod.h"
#include "routing.h"

namespace gd {
struct Live2DPatch {
    uintptr_t address;
    std::vector<uint8_t> before, after;
};

// Legacy mode ([outputs] Enabled=0 or absent): exactly the packaged behaviour.
// DisableLive2D zeroes both character IDs through the game's existing
// "no character" branch; DisableSideCompositing additionally skips the guarded
// side compositing blocks. Global Cubism updates, motion-completion callbacks,
// model cleanup and the saved selections are untouched. Preferred VAs are for
// the hash-gated Delta build, relocated through at().
inline std::vector<Live2DPatch> live2d_patches() {
    std::vector<Live2DPatch> patches;
    const auto& profile = target::get();
    for (const auto* patch : {&profile.live2d_menu, &profile.live2d_alternate, &profile.live2d_inline})
        patches.push_back({patch->address, patch->before.copy(), patch->after.copy()});
    if (config.disable_side_compositing)
        for (const auto* patch : {&profile.side_copy_left, &profile.side_copy_right, &profile.side_composite_copy})
            patches.push_back({patch->address, patch->before.copy(), patch->after.copy()});
    return patches;
}

// Routed mode: only work that provably belongs to a configured-off side.
//
//  - The two compositing sites per side are role-indexed by the game itself
//    (role table slots 1 and 2, left/right edge rectangles), so a disabled
//    side skips its own tile and its own blit while the opposite side, the
//    centre tile and the main (role 0) blit keep their original behaviour.
//  - Live2D characters are gated per side at the proven draw seam: the render
//    group index is the native screen index (0 main, 1 left, 2 right, 3 touch,
//    4/5 the compose canvases) and the static (character, placement) table maps
//    saved_characters[0] -> placements 1/3 -> group 1 and saved_characters[1]
//    -> placements 2/5 -> group 2. Each group is drawn by exactly one callback
//    thunk (sub_1801B5A70 / sub_1801B5A40) that forwards to the per-screen draw
//    dispatch, so returning from that thunk removes only that screen's Live2D
//    draw. The opposite side, the main screen, the touch panel, model creation,
//    the shared Cubism update, motion-completion callbacks and cleanup keep
//    running. The verify-only guards prove this build still encodes the same
//    mapping; if they fail the whole transaction aborts before any write.
inline std::vector<Live2DPatch> routed_render_patches() {
    std::vector<Live2DPatch> patches;
    const auto& profile = target::get();
    const bool suppress_left = routing::suppress_live2d_draw(routing::Role::Left);
    const bool suppress_right = routing::suppress_live2d_draw(routing::Role::Right);
    if (suppress_left || suppress_right) {
        for (const auto* guard :
             {&profile.live2d_screen_table_lo, &profile.live2d_screen_table_hi, &profile.live2d_group_placement1,
              &profile.live2d_group_placement2, &profile.live2d_group_placement3, &profile.live2d_group_placement5,
              &profile.live2d_group_main, &profile.live2d_group_touch, &profile.live2d_group_canvas_a,
              &profile.live2d_group_canvas_b, &profile.live2d_group_generic})
            patches.push_back({guard->address, guard->before.copy(), guard->after.copy()});
    }
    if (suppress_left)
        patches.push_back({profile.live2d_group_left.address, profile.live2d_group_left.before.copy(),
                           profile.live2d_group_left.after.copy()});
    if (suppress_right)
        patches.push_back({profile.live2d_group_right.address, profile.live2d_group_right.before.copy(),
                           profile.live2d_group_right.after.copy()});
    if (routing::suppress_side_compositing(routing::Role::Left))
        for (const auto* patch : {&profile.side_copy_left, &profile.composite_left})
            patches.push_back({patch->address, patch->before.copy(), patch->after.copy()});
    if (routing::suppress_side_compositing(routing::Role::Right))
        for (const auto* patch : {&profile.side_copy_right, &profile.composite_right})
            patches.push_back({patch->address, patch->before.copy(), patch->after.copy()});
    return patches;
}
} // namespace gd
