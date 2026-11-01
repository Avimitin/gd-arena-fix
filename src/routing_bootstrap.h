#pragma once
#include "mod.h"

// Bootstrap helpers shared by entry.cpp and the fixtures.
namespace gd::routing {
// True when `pointer` lies inside the loaded gdxg image (header range only; the
// pointer is never dereferenced).
bool image_contains(const void* pointer);

// The -WINDOW option answer is authorized only for the exact literal pointer
// and the two verified return sites, both compared as relocated addresses.
void configure_window_option(uintptr_t literal, uintptr_t topology_return, uintptr_t style_return);
void clear_window_option();
bool window_option_configured();
bool authorize_window_option(const void* name, uintptr_t return_address);
} // namespace gd::routing
