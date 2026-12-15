#pragma once
#include "mod.h"
#include "note_diagnostics.h"

namespace gd::shutters {
struct UvRect {
    float u0 = 0.f, v0 = 0.f, u1 = 1.f, v1 = 1.f;
};
UvRect cover_uv(unsigned src_w, unsigned src_h, float dst_w, float dst_h) noexcept;

void configure(const target::Profile& profile, std::vector<DiagnosticHook>& hooks);
void update();
IDirect3DBaseTexture9* substitute(IDirect3DBaseTexture9* original);
void reset();
} // namespace gd::shutters
