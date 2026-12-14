#pragma once
#include "inline_hook.h"
#include "note_diagnostics.h"
#include <array>

namespace gd {
struct SceneFrame {
    bool active = false;
    uint64_t serial = 0;
    double elapsed = 0;
};
const SceneFrame& scene_frame();
void begin_timing_frame(double elapsed);
void begin_scene_frame(uint64_t serial, double elapsed);
void end_scene_frame();
void track_scene_controller(void* controller);
std::array<uint32_t, 3> shared_counter_snapshot();
void finish_shared_counters(const std::array<uint32_t, 3>& before);

std::vector<DiagnosticHook> timer_hooks();
std::vector<InlineHook> timer_inline_hooks();
std::vector<DiagnosticHook> scene_timing_hooks();
std::vector<const target::Patch*> scene_timing_patches();
std::vector<InlineHook> scene_inline_hooks(bool autoplay = false);
std::vector<InlineHook> result_inline_hooks();
std::vector<InlineHook> effect_inline_hooks();
std::vector<InlineHook> song_inline_hooks();
std::vector<InlineHook> service_inline_hooks(bool autoplay = false);
std::vector<InlineHook> system_inline_hooks();
std::vector<InlineHook> tutorial_inline_hooks();
std::vector<InlineHook> drum_tutorial_inline_hooks();
std::vector<InlineHook> summary_inline_hooks();
std::vector<InlineHook> minigame_inline_hooks();
std::vector<InlineHook> arena_inline_hooks();
std::vector<InlineHook> options_inline_hooks();
} // namespace gd
