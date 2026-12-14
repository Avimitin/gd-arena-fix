#pragma once
#include "routing.h"
#include "routing_input.h"

namespace gd::routing::detail {
using SourceWindows = std::array<HWND, role_count>;
bool prepare(IDirect3DDevice9Ex* native_device, const Resolution& resolution, std::string& error,
             const SourceWindows& windows = {});
void release();
bool prepared();
FrameResult copy(const std::array<IDirect3DSurface9*, role_count>& sources, const Resolution& resolution);
FrameResult present_copies();
FrameResult present(const std::array<IDirect3DSurface9*, role_count>& sources, const Resolution& resolution);
bool read_game_sources(std::array<IDirect3DSurface9*, role_count>& sources, std::string& error);
bool validate_role_table(std::string& error);
HWND destination_window(Role role);
IDirect3DSwapChain9* destination_chain(Role role);
Role cadence_role(const Resolution& resolution);
bool expected_source_size(Role role, unsigned& width, unsigned& height);
void apply_source_contract(int64_t params, int slot);
} // namespace gd::routing::detail
