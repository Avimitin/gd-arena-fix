#pragma once
#include "mod.h"
#include "note_diagnostics.h"
#include <cstdint>
#include <filesystem>
#include <span>
#include <utility>
#include <vector>

namespace gd::notes {
struct DecodedFrame {
    unsigned duration_ms = 100;
    std::vector<uint8_t> bgra;
};
struct DecodedAnimation {
    unsigned width = 0, height = 0;
    std::vector<DecodedFrame> frames;
};
struct AnimationTimeline {
    std::vector<unsigned> cumulative_ms;
    unsigned total_ms = 0;
    void build(std::span<const DecodedFrame> frames);
    size_t frame_at(double elapsed_seconds) const;
};
std::pair<float, float> compute_quad_size(float orig_w, float orig_h, unsigned img_w, unsigned img_h,
                                          bool open_note) noexcept;
DecodedAnimation decode_animation_bytes(std::span<const uint8_t> data, unsigned max_dim = 1024);
DecodedAnimation decode_animation_file(const std::filesystem::path& path, unsigned max_dim = 1024);

struct GuitarNoteScope {
    int prev_player;
    int prev_lane;
    GuitarNoteScope(int player, int lane) noexcept;
    ~GuitarNoteScope() noexcept;
};
int gf_lane_for_index(int lane) noexcept;
int dm_lane_for_sprite(int sprite_index) noexcept;

void configure(const target::Profile& profile, std::vector<DiagnosticHook>& hooks);
IDirect3DBaseTexture9* substitute(IDirect3DBaseTexture9* original);
void reset();
} // namespace gd::notes
