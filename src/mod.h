#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d9.h>
#include <cstdint>
#include <string>
#include <vector>
#include "game_profile.h"
#include "key_bindings.h"
#include "character_paths.h"
#include "background_paths.h"

namespace gd {
struct Config {
    unsigned width = 1920, height = 1080, refresh = 60;
    bool diagnostics = false;
    bool profile_notes = false; // One-shot request, independent of verbose logging.
    bool disable_live2d = true;
    bool disable_side_compositing = true;
    unsigned animation_timing = 0;
    bool note_smoothing = true;
    bool autoplay = false;
    bool guitar_two_player = false;
    bool keyboard_navigation = false;
    bool fast_login = false;
    bool fast_startup = false;
    characters::Paths characters;
    backgrounds::Paths backgrounds;
    std::array<characters::Placement, std::size(characters::names)> placement{};
    bool live2d_auto_fit = true;
    navigation::KeyMap keys;
};
extern Config config;
extern HMODULE self, game;
void log(const char* format, ...);
double seconds();
bool write_memory(void* destination, const void* source, size_t size);
void** import_slot(HMODULE module, const char* name);
void** import_ordinal(HMODULE module, const char* dll, unsigned ordinal);
std::string sha256_file(const wchar_t* path);
bool validate_game(HMODULE module);
void* at(uintptr_t preferred_va);
template <class T = uint32_t> T& memory(uintptr_t va) {
    return *static_cast<T*>(at(va));
}
// Native function detours that must join the single installation transaction
// in install_timing_and_present(): every signature is validated before any
// mutation, and a failure rolls back both the timing patches and these hooks.
struct ExtraHook {
    void* target;
    void* replacement;
    void** original;
};
void set_transaction_hooks(std::vector<ExtraHook> hooks);
void hook_method(void* object, size_t count, size_t index, void* replacement);
void* original_method(void* object, size_t index);
void wrap_factory(IDirect3D9Ex* factory);
bool fit_output_window(HWND window, bool windowed, HMONITOR monitor);
bool compose();
IDirect3DSurface9* present_routed_overlay(IDirect3DDevice9Ex* native, IDirect3DSurface9* main, HWND output,
                                          unsigned width, unsigned height, bool stretch); // AddRef'd if composed
void release_canvas();
IDirect3DSurface9* physical_backbuffer(); // AddRef'd result; used by smoke test
void install_timing_and_present();
void initialize();
void capture_diagnostic_frame();
bool save_surface_bmp(IDirect3DDevice9Ex* owner, IDirect3DSurface9* surface, const wchar_t* path);
} // namespace gd
