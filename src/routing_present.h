#pragma once
#include "routing.h"
#include "routing_input.h"

namespace gd::routing {
namespace detail {
// Creates borderless swapchains on the native source device, or separate
// fullscreen devices on selected adapters. Called after source acquisition.
// An all-off configuration prepares successfully with no destination.
using SourceWindows = std::array<HWND, role_count>;
bool prepare(IDirect3DDevice9Ex* native_device, const Resolution& resolution, std::string& error,
             const SourceWindows& windows = {});
void release();
bool prepared();
// Copy + present phases. present() is what production calls; the split exists
// so the D3D fixture can read a destination back buffer between the copy and
// the flip.
FrameResult copy(const std::array<IDirect3DSurface9*, role_count>& sources, const Resolution& resolution);
FrameResult present_copies();
FrameResult present(const std::array<IDirect3DSurface9*, role_count>& sources, const Resolution& resolution);
// Reads the game's role table and 56-byte presentation records. Validates the
// slot range, vector bounds and surface identity before returning anything.
bool read_game_sources(std::array<IDirect3DSurface9*, role_count>& sources, std::string& error);
bool validate_role_table(std::string& error);
HWND destination_window(Role role);
IDirect3DSwapChain9* destination_chain(Role role);
Role cadence_role(const Resolution& resolution);
bool expected_source_size(Role role, unsigned& width, unsigned& height);
// Keeps D3DPRESENT_PARAMETERS and the 56-byte record dimensions in step with
// the native logical source size, and hides disabled roles.
void apply_source_contract(int64_t params, int slot);
} // namespace detail
} // namespace gd::routing
