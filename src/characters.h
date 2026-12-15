#pragma once
#include "note_diagnostics.h"
#include "model_assets.h"

namespace gd::characters {
void configure(const target::Profile&, std::vector<DiagnosticHook>&);
IDirect3DDevice9* device();
void reset();
bool draw_pmx(size_t slot, const float* projection);
bool draw_image(size_t slot, const float* projection);
} // namespace gd::characters
