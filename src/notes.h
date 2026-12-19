#pragma once
#include "mod.h"
#include "note_diagnostics.h"
#include <cstdint>
#include <filesystem>
#include <span>
#include <utility>
#include <vector>

namespace gd {
struct InlineHook;
}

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

void flush_sprite_and_invalidate(const target::Profile& profile) noexcept;
double hit_effect_elapsed_seconds(int age, bool long_effect, unsigned total_ms) noexcept;
size_t hit_effect_frame_index(const AnimationTimeline& timeline, int age, bool long_effect) noexcept;

enum class HitLeafResult : uint8_t { Native = 0, Custom = 1, Suppress = 2 };
struct HitLeafCustom {
    IDirect3DTexture9* texture = nullptr;
    unsigned width = 0;
    unsigned height = 0;
};
HitLeafResult inspect_hit_effect_leaf(const uint8_t* node, HitLeafCustom& out) noexcept;

void register_hit_effect_hooks(const target::Profile& profile, std::vector<InlineHook>& hooks);

inline constexpr uint32_t kHitEffectAfpTexBase = 0x7FFF10u;
inline constexpr uint32_t kHitEffectAfpSuppressTexId = 0x7FFF20u;
inline constexpr uint32_t kHitEffectAfpTexEnd = 0x7FFF21u;
int parse_hit_effect_afp_texture(const char* name) noexcept;
bool hit_effect_afp_ready() noexcept;
uint32_t hit_effect_afp_tex_id(int parsed_kind) noexcept;
IDirect3DTexture9* hit_effect_afp_texture(uint32_t tex_id, IDirect3DDevice9* dev, unsigned& width,
                                          unsigned& height) noexcept;
} // namespace gd::notes
