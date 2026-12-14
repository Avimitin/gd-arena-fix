#pragma once
#include "mod.h"
#include "routing.h"

namespace gd {
struct Live2DPatch {
    uintptr_t address;
    std::vector<uint8_t> before, after;
};
inline std::vector<Live2DPatch> live2d_patches() {
    std::vector<Live2DPatch> out;
    const auto& p = target::get();
    auto add = [&](const target::Patch& pt) { out.push_back({pt.address, pt.before.copy(), pt.after.copy()}); };
    add(p.live2d_menu), add(p.live2d_alternate), add(p.live2d_inline);
    (void)(config.disable_side_compositing &&
           (add(p.side_copy_left), add(p.side_copy_right), add(p.side_composite_copy), 1));
    return out;
}
inline std::vector<Live2DPatch> routed_render_patches() {
    std::vector<Live2DPatch> out;
    const auto& p = target::get();
    auto add = [&](const target::Patch& pt) { out.push_back({pt.address, pt.before.copy(), pt.after.copy()}); };
    const bool sl = routing::suppress_live2d_draw(routing::Role::Left),
               sr = routing::suppress_live2d_draw(routing::Role::Right);
    if (sl || sr)
        for (const auto* g :
             {&p.live2d_screen_table_lo, &p.live2d_screen_table_hi, &p.live2d_group_placement1,
              &p.live2d_group_placement2, &p.live2d_group_placement3, &p.live2d_group_placement5, &p.live2d_group_main,
              &p.live2d_group_touch, &p.live2d_group_canvas_a, &p.live2d_group_canvas_b, &p.live2d_group_generic})
            add(*g);
    (void)(sl && (add(p.live2d_group_left), 1)), (void)(sr && (add(p.live2d_group_right), 1));
    (void)(routing::suppress_side_compositing(routing::Role::Left) &&
           (add(p.side_copy_left), add(p.composite_left), 1));
    (void)(routing::suppress_side_compositing(routing::Role::Right) &&
           (add(p.side_copy_right), add(p.composite_right), 1));
    return out;
}
} // namespace gd
