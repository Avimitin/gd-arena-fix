#include "../src/mod.h"
#include "../src/autoplay.h"
#include "../src/backgrounds.h"
#include "../src/timing_math.h"
#include "../src/config.h"
#include "../src/live2d.h"
#include "../src/routing.h"
#include "../src/routing_present.h"
#include <algorithm>
#include <cstdio>
#include <cmath>
#include <stdexcept>
#include <fstream>
#include <iterator>
#include <vector>
#include "../third_party/minhook/include/MinHook.h"

static void check(bool condition, const char* text) {
    if (!condition)
        throw std::runtime_error(text);
}
static void guitar_dependency_test() {
    struct EnvGuard {
        const wchar_t* names[2]{L"GDMOD_ExperimentalGuitar2P", L"GDMOD_KeyboardNavigation"};
        DWORD required[2]{};
        std::vector<wchar_t> previous[2];
        EnvGuard() {
            for (int i = 0; i < 2; ++i) {
                required[i] = GetEnvironmentVariableW(names[i], nullptr, 0);
                previous[i].resize(required[i]);
                if (required[i])
                    GetEnvironmentVariableW(names[i], previous[i].data(), required[i]);
            }
        }
        ~EnvGuard() {
            for (int i = 0; i < 2; ++i)
                SetEnvironmentVariableW(names[i], required[i] ? previous[i].data() : nullptr);
        }
    } env;
    wchar_t directory[MAX_PATH]{}, path[MAX_PATH]{};
    check(GetTempPathW(MAX_PATH, directory) > 0, "temporary directory for guitar dependency test");
    check(GetTempFileNameW(directory, L"gdn", 0, path) != 0, "temporary INI for guitar dependency test");
    struct FileGuard {
        const wchar_t* path;
        ~FileGuard() {
            DeleteFileW(path);
        }
    } file{path};
    for (int keyboard = 0; keyboard <= 1; ++keyboard)
        for (int guitar = 0; guitar <= 1; ++guitar) {
            SetEnvironmentVariableW(L"GDMOD_ExperimentalGuitar2P", guitar ? L"1" : L"0");
            SetEnvironmentVariableW(L"GDMOD_KeyboardNavigation", keyboard ? L"1" : L"0");
            const auto config = gd::read_config(path);
            const bool expected = keyboard && guitar;
            check(config.keyboard_navigation == (keyboard != 0), "keyboard navigation follows toggle");
            check(config.guitar_two_player == expected && gd::read_guitar_two_player(path) == expected,
                  "guitar two-player follows both toggles AND");
        }
}
static void note_config_test() {
    guitar_dependency_test();
    wchar_t directory[MAX_PATH]{}, path[MAX_PATH]{};
    check(GetTempPathW(MAX_PATH, directory) > 0, "temporary directory for note configuration test");
    check(GetTempFileNameW(directory, L"gdn", 0, path) != 0, "temporary INI for note configuration test");
    constexpr wchar_t setting[] = L"GDMOD_NoteSmoothing";
    const DWORD required = GetEnvironmentVariableW(setting, nullptr, 0);
    std::vector<wchar_t> previous(required);
    if (required)
        GetEnvironmentVariableW(setting, previous.data(), required);
    struct Cleanup {
        const wchar_t* path;
        const wchar_t* setting;
        bool had_environment;
        const wchar_t* previous;
        ~Cleanup() {
            DeleteFileW(path);
            SetEnvironmentVariableW(setting, had_environment ? previous : nullptr);
        }
    } cleanup{path, setting, required != 0, previous.empty() ? nullptr : previous.data()};
    SetEnvironmentVariableW(setting, nullptr);
    check(WritePrivateProfileStringW(L"display", L"Refresh", L"120", path) != FALSE,
          "write temporary note configuration INI");
    const auto missing = gd::read_config(path);
    check(missing.note_smoothing, "missing NoteSmoothing key defaults to enabled");
    check(WritePrivateProfileStringW(L"display", L"NoteSmoothing", L"0", path) != FALSE,
          "write explicit NoteSmoothing opt-out");
    check(!gd::read_config(path).note_smoothing, "NoteSmoothing=0 explicitly disables smoothing");
    puts("PASS: note smoothing defaults on and accepts an explicit INI opt-out");
}
static void output_resolution_config_test() {
    constexpr unsigned supported[][2]{{1280, 720}, {1920, 1080}, {2560, 1440}, {3840, 2160}};
    constexpr unsigned refresh_rates[]{60, 120, 144, 160, 240};
    gd::Config config{};
    for (const auto& resolution : supported) {
        config.width = resolution[0];
        config.height = resolution[1];
        for (const unsigned refresh : refresh_rates) {
            config.refresh = refresh;
            check(gd::valid_config(config), "supported output resolution and Refresh rate are accepted");
        }
    }
    constexpr unsigned rejected[][2]{{0, 0}, {1280, 1080}, {1920, 1200}, {2560, 1600}, {3840, 1440}};
    for (const auto& resolution : rejected) {
        config.width = resolution[0];
        config.height = resolution[1];
        check(!gd::valid_config(config), "unsupported output resolution is rejected");
    }
    config.width = 1920;
    config.height = 1080;
    config.refresh = 59;
    check(!gd::valid_config(config), "refresh below 60 is rejected");
    puts("PASS: only the four supported output sizes and refresh rates of at least 60 Hz are accepted");
}
#include "method_lookup.h"
#include "animations.h"
#include "timing.h"
#include "scene_timing.h"
#include "inline_hook.h"
#include "guitar_two_player_test.h"
#include "hand_sync_test.h"
#include "selection_diagnostics.h"
#include "selection_motion.h"
#include "note_clock.h"
#include "note_rendering.h"
#include "dm_note_rendering.h"
extern "C" HRESULT gd_vs_constant_fixture(void*, IDirect3DDevice9Ex*, UINT, const float*, UINT);
extern "C" char gd_vs_constant_fixture_return;
static D3DSWAPEFFECT native_smoke_effect = D3DSWAPEFFECT_DISCARD;
static unsigned output_width = 1920, output_height = 1080;
static void hr(HRESULT result, const char* text) {
    if (FAILED(result)) {
        printf("HRESULT %08lx: %s\n", result, text);
        throw std::runtime_error(text);
    }
}
static void check_input_extent(HWND window, bool windowed = false) {
    RECT client{};
    check(GetClientRect(window, &client) != FALSE, "input client rectangle available");
    if (windowed)
        check(client.right > 0 && client.bottom > 0 && client.right <= int(output_width) &&
                  client.bottom <= int(output_height),
              "windowed client fits within output extent (Windows may constrain decorations)");
    else
        check(client.right == int(output_width) && client.bottom == int(output_height),
              "fullscreen input client matches requested output");
    // The real game normalizes WM_MOUSE/WM_TOUCH coordinates to 800x1280.
    const int input_x = int(float(client.right - 1) / client.right * 800.0f);
    const int input_y = int(float(client.bottom - 1) / client.bottom * 1280.0f);
    check(input_x == 799 && input_y >= 1278, "physical right/bottom reach full game input range");
}
static void fullscreen_window_test() {
    HWND window = CreateWindowExW(0, L"STATIC", L"gd-arena-fix hidden fullscreen geometry test", WS_POPUP, 0, 0, 3840,
                                  2160, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    check(window != nullptr, "hidden fullscreen-style window");
    RECT before{};
    GetClientRect(window, &before);
    check(before.right == 3840 && before.bottom == 2160, "reproduce stale 4K fullscreen client");
    check(int(1919.0f / before.right * 800.0f) == 399, "reproduce half-width input reach");
    HMONITOR monitor = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
    check(gd::fit_output_window(window, false, monitor), "resize fullscreen client independently of backbuffer");
    check_input_extent(window);
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    check(GetMonitorInfoW(monitor, &info) != FALSE, "fullscreen target monitor");
    POINT origin{};
    check(ClientToScreen(window, &origin) != FALSE && origin.x == info.rcMonitor.left && origin.y == info.rcMonitor.top,
          "fullscreen client starts at target monitor origin");
    DestroyWindow(window);
    puts("PASS: fullscreen-style 4K HWND resized to requested output, pointer reaches right/bottom, correct monitor "
         "origin");
}
static std::vector<uint32_t> read_surface(IDirect3DDevice9Ex* device, IDirect3DSurface9* surface,
                                          const D3DSURFACE_DESC& desc) {
    IDirect3DSurface9* readable = nullptr;
    hr(device->CreateOffscreenPlainSurface(desc.Width, desc.Height, desc.Format, D3DPOOL_SYSTEMMEM, &readable, nullptr),
       "create readback surface");
    hr(device->GetRenderTargetData(surface, readable), "read surface data");
    D3DLOCKED_RECT lock{};
    hr(readable->LockRect(&lock, nullptr, D3DLOCK_READONLY), "lock surface readback");
    std::vector<uint32_t> pixels(size_t(desc.Width) * desc.Height);
    for (unsigned y = 0; y < desc.Height; ++y)
        memcpy(pixels.data() + size_t(y) * desc.Width, static_cast<const uint8_t*>(lock.pBits) + size_t(y) * lock.Pitch,
               size_t(desc.Width) * 4);
    readable->UnlockRect();
    readable->Release();
    return pixels;
}
static uint32_t physical_pixel(const std::vector<uint32_t>& pixels, const D3DSURFACE_DESC& desc, unsigned x,
                               unsigned y) {
    check(x < desc.Width && y < desc.Height, "pixel lies within surface");
    return pixels[size_t(y) * desc.Width + x] & 0xffffff;
}
static uint32_t main_pixel(const std::vector<uint32_t>& pixels, const D3DSURFACE_DESC& desc, unsigned x, unsigned y) {
    // Main-output readback coordinates below are expressed on a 1080p reference
    // grid so the same probes cover every supported native size.
    check(desc.Width == output_width && desc.Height == output_height, "main pixel probe matches selected output");
    const unsigned physical_x = unsigned((uint64_t(x) * output_width + 960) / 1920);
    const unsigned physical_y = unsigned((uint64_t(y) * output_height + 540) / 1080);
    return physical_pixel(pixels, desc, physical_x, physical_y);
}
static uintptr_t com_identity(IUnknown* object) {
    IUnknown* identity = nullptr;
    if (!object || FAILED(object->QueryInterface(IID_IUnknown, reinterpret_cast<void**>(&identity))))
        return 0;
    const auto result = reinterpret_cast<uintptr_t>(identity);
    identity->Release();
    return result;
}
static IDirect3DVertexShader9* make_afp_style_vertex_shader(IDirect3DDevice9Ex* device) {
    // D3DXAssembleShader output for `vs.1.1; mov oPos, c0; mov oD0, c1`.
    // c0 is set offscreen so a vertex shader that processes XYZRHW vertices
    // would clip this geometry; POSITIONT should bypass it.
    static constexpr DWORD bytecode[]{0xfffe0101, 0x00000001, 0xc00f0000, 0xa0e40000,
                                      0x00000001, 0xd00f0000, 0xa0e40001, 0x0000ffff};
    IDirect3DVertexShader9* shader = nullptr;
    hr(device->CreateVertexShader(bytecode, &shader), "create AFP-style vertex shader");
    check(shader != nullptr, "create AFP-style vertex shader");
    return shader;
}
static IDirect3DVertexShader9* make_afp_font_projection_shader(IDirect3DDevice9Ex* device) {
    // D3DXAssembleShader output for the game-like FVF 0x142 inputs:
    // vs.1.1; dcl_position v0; dcl_color v1; dcl_texcoord0 v2;
    // m4x4 oPos,v0,c0; mov oD0,v1; mov oT0.xy,v2
    static constexpr DWORD bytecode[]{0xfffe0101, 0x0000001f, 0x80000000, 0x900f0000, 0x0000001f, 0x8000000a,
                                      0x900f0001, 0x0000001f, 0x80000005, 0x900f0002, 0x00000014, 0xc00f0000,
                                      0x90e40000, 0xa0e40000, 0x00000001, 0xd00f0000, 0x90e40001, 0x00000001,
                                      0xe0030000, 0x90e40002, 0x0000ffff};
    IDirect3DVertexShader9* shader = nullptr;
    hr(device->CreateVertexShader(bytecode, &shader), "create AFP font-projection vertex shader");
    check(shader != nullptr, "create AFP font-projection vertex shader");
    return shader;
}
static void afp_font_projection_test(IDirect3DDevice9Ex* device, IDirect3DSurface9* logical,
                                     const D3DSURFACE_DESC& desc) {
    const auto saved_game = gd::game;
    const auto saved_profile = gd::target::selected;
    check(gd::target::select(gd::target::supported[0]->sha256), "select profile for AFP font projection test");
    const auto& profile = gd::target::get();
    const uintptr_t fixture_return = reinterpret_cast<uintptr_t>(&gd_vs_constant_fixture_return);
    const uintptr_t return_offset = profile.font_projection_constants_return - profile.preferred_base;
    gd::game = reinterpret_cast<HMODULE>(fixture_return - return_offset);
    check(reinterpret_cast<uintptr_t>(gd::at(profile.font_projection_constants_return)) == fixture_return,
          "synthetic game base relocates font-projection callsite to assembly fixture");

    auto vtable = *reinterpret_cast<void***>(device);
    void* set_constants = vtable[94];
    auto fixture_call = [&](UINT start, const float* values, UINT count) {
        return gd_vs_constant_fixture(set_constants, device, start, values, count);
    };
    const auto close = [](float a, float b) { return std::abs(a - b) < 1e-7f; };
    float physical_projection[16]{
        2.0f / float(output_width), 0, 0, -1, 0, -2.0f / float(output_height), 0, 1, 0, 0, -0.5f, 0.5f, 0, 0, 0, 1};
    float original_projection[16];
    memcpy(original_projection, physical_projection, sizeof(physical_projection));
    float observed[16]{};
    hr(device->SetVertexShaderConstantF(0, physical_projection, 4), "set physical-output font projection");
    hr(device->GetVertexShaderConstantF(0, observed, 4), "read non-font-caller projection constants");
    check(memcmp(observed, physical_projection, sizeof(observed)) == 0,
          "ordinary constant upload bypasses font projection correction");

    const float unrelated[16]{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
    hr(fixture_call(4, unrelated, 4), "fixture upload to unrelated vertex constants");
    float unrelated_observed[16]{};
    hr(device->GetVertexShaderConstantF(4, unrelated_observed, 4), "read unrelated vertex constants");
    check(memcmp(unrelated_observed, unrelated, sizeof(unrelated)) == 0,
          "font correction leaves nonzero-start constant uploads unchanged");
    hr(fixture_call(0, physical_projection, 3), "fixture short font-constant upload");
    hr(device->GetVertexShaderConstantF(0, observed, 4), "read short font-constant upload");
    check(memcmp(observed, physical_projection, sizeof(observed)) == 0,
          "font correction requires the complete four-register projection upload");

    IDirect3DSurface9* auxiliary = nullptr;
    hr(device->CreateRenderTarget(320, 240, desc.Format, D3DMULTISAMPLE_NONE, 0, FALSE, &auxiliary, nullptr),
       "create auxiliary target for font projection isolation");
    D3DVIEWPORT9 small_main_viewport{0, 0, 200, 160, 0.0f, 1.0f};
    hr(device->SetViewport(&small_main_viewport), "reduce main viewport before auxiliary target bind");
    hr(device->SetRenderTarget(0, auxiliary), "bind auxiliary target for font projection isolation");
    hr(fixture_call(0, physical_projection, 4), "fixture font constants on auxiliary target");
    hr(device->GetVertexShaderConstantF(0, observed, 4), "read auxiliary-target font constants");
    check(memcmp(observed, physical_projection, sizeof(observed)) == 0,
          "font projection is untouched on an auxiliary target");
    auxiliary->Release();
    hr(device->SetRenderTarget(0, logical), "rebind native canvas for font projection");
    D3DVIEWPORT9 full_viewport{0, 0, 3840, 2160, 0.0f, 1.0f};
    hr(device->SetViewport(&full_viewport), "restore logical viewport for font projection");
    RECT full_scissor{0, 0, 3840, 2160};
    hr(device->SetScissorRect(&full_scissor), "restore logical scissor for font projection");

    auto shader = make_afp_font_projection_shader(device);
    IDirect3DTexture9* atlas = nullptr;
    hr(device->CreateTexture(2, 2, 1, D3DUSAGE_DYNAMIC, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &atlas, nullptr),
       "create solid font-atlas texture");
    D3DLOCKED_RECT atlas_lock{};
    hr(atlas->LockRect(0, &atlas_lock, nullptr, D3DLOCK_DISCARD), "lock solid font-atlas texture");
    for (unsigned y = 0; y < 2; ++y) {
        auto row = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(atlas_lock.pBits) + y * atlas_lock.Pitch);
        row[0] = row[1] = 0xffffffff;
    }
    atlas->UnlockRect(0);

    hr(device->SetRenderTarget(0, logical), "bind native canvas for font glyph repro");
    hr(device->SetViewport(&full_viewport), "set full logical viewport for font glyph repro");
    hr(device->SetScissorRect(&full_scissor), "set full logical scissor for font glyph repro");
    hr(device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE), "disable scissor for font repro clear");
    hr(device->Clear(0, nullptr, D3DCLEAR_TARGET, 0xff000000, 1.0f, 0), "clear before clipped font repro");
    hr(device->SetRenderState(D3DRS_SCISSORTESTENABLE, TRUE), "enable scissor for font repro");
    hr(device->SetRenderState(D3DRS_ZENABLE, FALSE), "disable depth for font repro");
    hr(device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE), "disable culling for font repro");
    hr(device->SetPixelShader(nullptr), "select fixed-function font pixel path");
    hr(device->SetVertexShader(shader), "bind AFP font-projection vertex shader");
    hr(device->SetFVF(0x142), "set AFP XYZ diffuse texture FVF");
    hr(device->SetTexture(0, atlas), "bind solid font-atlas texture");
    hr(device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE), "modulate glyph and diffuse color");
    hr(device->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE), "select glyph texture color");
    hr(device->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE), "select glyph vertex color");
    hr(device->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE), "modulate glyph and diffuse alpha");
    hr(device->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE), "select glyph texture alpha");
    hr(device->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE), "select glyph vertex alpha");
    hr(device->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT), "set font atlas point minification");
    hr(device->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT), "set font atlas point magnification");
    hr(device->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE), "disable font atlas mip filtering");

    struct FontVertex {
        float x, y, z;
        D3DCOLOR color;
        float u, v;
    };
    static_assert(sizeof(FontVertex) == 24);
    const FontVertex glyph_quad[]{{3231.0f, 707.0f, 0.5f, 0xff00ff00, 0.0f, 0.0f},
                                  {3305.0f, 707.0f, 0.5f, 0xff00ff00, 1.0f, 0.0f},
                                  {3231.0f, 780.0f, 0.5f, 0xff00ff00, 0.0f, 1.0f},
                                  {3305.0f, 780.0f, 0.5f, 0xff00ff00, 1.0f, 1.0f}};
    const std::vector<uint8_t> original_glyph(reinterpret_cast<const uint8_t*>(glyph_quad),
                                              reinterpret_cast<const uint8_t*>(glyph_quad) + sizeof(glyph_quad));
    hr(device->SetVertexShaderConstantF(0, physical_projection, 4), "restore physical font projection for repro");
    hr(device->BeginScene(), "begin clipped font glyph repro");
    hr(device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, glyph_quad, sizeof(FontVertex)),
       "draw AFP-style FVF 0x142 font glyph with physical projection");
    hr(device->EndScene(), "end clipped font glyph repro");
    auto pixels = read_surface(device, logical, desc);
    if (output_width == 3840 && output_height == 2160)
        check(main_pixel(pixels, desc, 1625, 365) == 0x00ff00,
              "4K output projection already places the far-right game glyph correctly");
    else
        check(main_pixel(pixels, desc, 1625, 365) == 0x000000,
              "lower-resolution font projection clips far-right 4K glyph before correction");

    hr(fixture_call(0, physical_projection, 4), "fixture font projection correction at exact game return address");
    hr(device->GetVertexShaderConstantF(0, observed, 4), "read corrected font projection");
    check(close(observed[0], 2.0f / 3840.0f) && close(observed[5], -2.0f / 2160.0f),
          "font callsite uploads logical 4K projection scales");
    for (unsigned i = 0; i < 16; ++i)
        if (i != 0 && i != 5)
            check(observed[i] == physical_projection[i], "font projection correction preserves other constants");
    check(memcmp(physical_projection, original_projection, sizeof(physical_projection)) == 0,
          "font correction leaves the caller's matrix memory unchanged");
    hr(device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE), "disable scissor for corrected font clear");
    hr(device->Clear(0, nullptr, D3DCLEAR_TARGET, 0xff000000, 1.0f, 0), "clear before corrected font glyph");
    hr(device->SetRenderState(D3DRS_SCISSORTESTENABLE, TRUE), "enable scissor for corrected font glyph");
    hr(device->BeginScene(), "begin corrected font glyph repro");
    hr(device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, glyph_quad, sizeof(FontVertex)),
       "draw corrected AFP-style FVF 0x142 font glyph");
    hr(device->EndScene(), "end corrected font glyph repro");
    check(memcmp(glyph_quad, original_glyph.data(), sizeof(glyph_quad)) == 0,
          "projection correction leaves glyph vertex bytes unchanged");
    pixels = read_surface(device, logical, desc);
    check(main_pixel(pixels, desc, 1625, 365) == 0x00ff00 && main_pixel(pixels, desc, 1200, 365) == 0x000000,
          "corrected 4K projection brings far-right dynamic text glyphs into the native canvas");

    hr(device->SetVertexShader(nullptr), "clear AFP font-projection shader");
    hr(device->SetTexture(0, nullptr), "clear font-atlas texture");
    atlas->Release();
    shader->Release();
    gd::game = saved_game;
    gd::target::selected = saved_profile;
    puts("PASS: AFP FVF 0x142 text projection correction, callsite gating, clipping, and auxiliary-target isolation");
}
static void main_canvas_test(IDirect3DDevice9Ex* device, IDirect3DSurface9* logical, const D3DSURFACE_DESC& desc) {
    check(desc.Width == output_width && desc.Height == output_height, "main canvas has requested output dimensions");
    D3DVIEWPORT9 observed_viewport{};
    hr(device->GetViewport(&observed_viewport), "get viewport immediately after native canvas creation");
    check(observed_viewport.X == 0 && observed_viewport.Y == 0 && observed_viewport.Width == 3840 &&
              observed_viewport.Height == 2160,
          "initial native viewport is reported in logical 4K coordinates");
    D3DVIEWPORT9 viewport{0, 0, 3840, 2160, 0.0f, 1.0f};
    hr(device->SetViewport(&viewport), "set logical viewport");
    hr(device->GetViewport(&observed_viewport), "get logical viewport");
    check(observed_viewport.X == viewport.X && observed_viewport.Y == viewport.Y &&
              observed_viewport.Width == viewport.Width && observed_viewport.Height == viewport.Height,
          "viewport reads in logical coordinates");
    RECT scissor{0, 0, 1920, 1080};
    hr(device->SetScissorRect(&scissor), "set logical scissor");
    RECT observed_scissor{};
    hr(device->GetScissorRect(&observed_scissor), "get logical scissor");
    check(memcmp(&scissor, &observed_scissor, sizeof(scissor)) == 0, "scissor reads in logical coordinates");
    RECT oversized_scissor{0, 0, 7680, 4320};
    hr(device->SetScissorRect(&oversized_scissor), "set oversized logical AFP scissor");
    hr(device->GetScissorRect(&observed_scissor), "get oversized logical AFP scissor");
    check(memcmp(&oversized_scissor, &observed_scissor, sizeof(oversized_scissor)) == 0,
          "oversized AFP scissor is accepted and remains in logical coordinates");
    hr(device->SetScissorRect(&scissor), "restore half-size logical scissor");

    IDirect3DStateBlock9* block = nullptr;
    hr(device->CreateStateBlock(D3DSBT_ALL, &block), "create native state block");
    D3DVIEWPORT9 other_viewport{320, 216, 960, 540, 0.0f, 1.0f};
    RECT other_scissor{320, 216, 1280, 756};
    hr(device->SetViewport(&other_viewport), "change viewport before state capture");
    hr(device->SetScissorRect(&other_scissor), "change scissor before state capture");
    hr(block->Capture(), "capture native state block");
    hr(device->SetViewport(&viewport), "change viewport after state capture");
    RECT changed_scissor{0, 0, 3840, 2160};
    hr(device->SetScissorRect(&changed_scissor), "change scissor after state capture");
    hr(block->Apply(), "apply native state block");
    block->Release();
    hr(device->GetViewport(&observed_viewport), "get viewport after state restore");
    hr(device->GetScissorRect(&observed_scissor), "get scissor after state restore");
    D3DVIEWPORT9 expected_viewport = other_viewport;
    RECT expected_scissor = other_scissor;
    if (output_width == 1280) {
        expected_viewport = {318, 216, 963, 540, 0.0f, 1.0f};
        expected_scissor = {318, 216, 1281, 756};
    } else if (output_width == 2560) {
        expected_viewport = {319, 216, 962, 540, 0.0f, 1.0f};
        expected_scissor = {319, 216, 1281, 756};
    }
    check(observed_viewport.X == expected_viewport.X && observed_viewport.Y == expected_viewport.Y &&
              observed_viewport.Width == expected_viewport.Width &&
              observed_viewport.Height == expected_viewport.Height,
          "state block restores rationally scaled viewport bounds");
    check(memcmp(&expected_scissor, &observed_scissor, sizeof(expected_scissor)) == 0,
          "state block restores the enclosing logical scissor bounds for the selected scale");

    hr(device->SetRenderTarget(0, logical), "bind native canvas");
    viewport = {0, 0, 3840, 2160, 0.0f, 1.0f};
    hr(device->SetViewport(&viewport), "set full logical viewport for projected drawing");
    scissor = {0, 0, 1920, 1080};
    hr(device->SetScissorRect(&scissor), "set half-size logical scissor");
    hr(device->SetRenderState(D3DRS_SCISSORTESTENABLE, TRUE), "enable scissor test");
    hr(device->SetRenderState(D3DRS_LIGHTING, FALSE), "disable fixed-function lighting");
    hr(device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE), "disable triangle culling");
    hr(device->SetRenderState(D3DRS_ZENABLE, FALSE), "disable depth testing for smoke geometry");
    D3DMATRIX identity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    hr(device->SetTransform(D3DTS_WORLD, &identity), "set identity world transform");
    hr(device->SetTransform(D3DTS_VIEW, &identity), "set identity view transform");
    hr(device->SetTransform(D3DTS_PROJECTION, &identity), "set identity projection transform");
    hr(device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE), "disable scissor while testing Clear rectangles");
    hr(device->Clear(0, nullptr, D3DCLEAR_TARGET, 0xff0000ff, 1.0f, 0), "clear native canvas blue");
    D3DRECT logical_clear{0, 0, 1920, 1080};
    hr(device->Clear(1, &logical_clear, D3DCLEAR_TARGET, 0xffff0000, 1.0f, 0), "clear logical half-size rectangle");
    auto clear_pixels = read_surface(device, logical, desc);
    check(main_pixel(clear_pixels, desc, 900, 400) == 0xff0000 &&
              main_pixel(clear_pixels, desc, 1200, 400) == 0x0000ff &&
              main_pixel(clear_pixels, desc, 900, 700) == 0x0000ff,
          "clear rectangle scales from logical to native coordinates");
    hr(device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE), "disable scissor for full canvas clear");
    hr(device->Clear(0, nullptr, D3DCLEAR_TARGET, 0xff000000, 1.0f, 0), "clear native canvas black");
    hr(device->SetRenderState(D3DRS_SCISSORTESTENABLE, TRUE), "enable scissor for projected drawing");
    struct Vertex {
        float x, y, z;
        D3DCOLOR color;
    };
    const Vertex triangle[]{
        {-1.0f, -1.0f, 0.5f, 0xff00ff00}, {1.0f, -1.0f, 0.5f, 0xff00ff00}, {0.0f, 1.0f, 0.5f, 0xff00ff00}};
    hr(device->SetFVF(D3DFVF_XYZ | D3DFVF_DIFFUSE), "set projected triangle format");
    hr(device->BeginScene(), "begin projected drawing");
    hr(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, triangle, sizeof(Vertex)), "draw projected triangle");
    hr(device->EndScene(), "end projected drawing");
    auto pixels = read_surface(device, logical, desc);
    check(main_pixel(pixels, desc, 900, 200) == 0x00ff00, "logical projection reaches expected native pixel");
    check(main_pixel(pixels, desc, 1200, 200) == 0x000000, "logical scissor clips projected native drawing");
    check(main_pixel(pixels, desc, 480, 700) == 0x000000, "logical scissor clips projected drawing vertically");

    // The game also submits XYZRHW vertices in its 4K screen coordinate space.
    // This FVF is 28 bytes: XYZRHW, diffuse color, and one texture coordinate.
    struct TransformedVertex {
        float x, y, z, rhw;
        D3DCOLOR color;
        float u, v;
    };
    static_assert(sizeof(TransformedVertex) == 28);
    const TransformedVertex logical_quad[]{
        {2800.5f, 1400.5f, 0.5f, 1.0f, 0xff00ff00, 0, 0}, {3400.5f, 1400.5f, 0.5f, 1.0f, 0xff00ff00, 1, 0},
        {2800.5f, 2000.5f, 0.5f, 1.0f, 0xff00ff00, 0, 1}, {3400.5f, 1400.5f, 0.5f, 1.0f, 0xff00ff00, 1, 0},
        {3400.5f, 2000.5f, 0.5f, 1.0f, 0xff00ff00, 1, 1}, {2800.5f, 2000.5f, 0.5f, 1.0f, 0xff00ff00, 0, 1}};
    const std::vector<uint8_t> original_quad(reinterpret_cast<const uint8_t*>(logical_quad),
                                             reinterpret_cast<const uint8_t*>(logical_quad) + sizeof(logical_quad));
    hr(device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE), "disable scissor for transformed drawing clear");
    hr(device->Clear(0, nullptr, D3DCLEAR_TARGET, 0xff000000, 1.0f, 0), "clear before transformed drawing");
    hr(device->SetRenderState(D3DRS_SCISSORTESTENABLE, TRUE), "enable scissor for transformed drawing");
    RECT full_scissor{0, 0, 3840, 2160};
    hr(device->SetScissorRect(&full_scissor), "set full logical scissor for transformed drawing");
    hr(device->SetFVF(0x144), "set game's XYZRHW diffuse texture FVF");
    hr(device->BeginScene(), "begin transformed drawing");
    hr(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, logical_quad, sizeof(TransformedVertex)),
       "draw 28-byte transformed quad");
    hr(device->EndScene(), "end transformed drawing");
    check(memcmp(logical_quad, original_quad.data(), sizeof(logical_quad)) == 0,
          "native vertex scaling leaves caller vertex memory unchanged");
    pixels = read_surface(device, logical, desc);
    check(main_pixel(pixels, desc, 1500, 800) == 0x00ff00 && main_pixel(pixels, desc, 1380, 800) == 0x000000 &&
              main_pixel(pixels, desc, 1720, 800) == 0x000000,
          "logical XYZRHW quad maps to the lower-right native area");
    struct EdgeProbe {
        unsigned outside_left, inside_left, inside_right, outside_right, y;
    };
    EdgeProbe edges{};
    if (output_width == 1280)
        edges = {933, 934, 1133, 1134, 533};
    else if (output_width == 1920)
        edges = {1399, 1400, 1699, 1700, 800};
    else if (output_width == 2560)
        edges = {1866, 1867, 2266, 2267, 1067};
    else
        edges = {2800, 2801, 3400, 3401, 1600};
    check(physical_pixel(pixels, desc, edges.outside_left, edges.y) == 0x000000 &&
              physical_pixel(pixels, desc, edges.inside_left, edges.y) == 0x00ff00 &&
              physical_pixel(pixels, desc, edges.inside_right, edges.y) == 0x00ff00 &&
              physical_pixel(pixels, desc, edges.outside_right, edges.y) == 0x000000,
          "transformed quad includes its left edge and excludes its right edge at the selected rational scale");

    // AFP binds its programmable vertex shader, then selects FVF 0x144 before
    // submitting these screen-space vertices. POSITIONT must still bypass the
    // shader's clip-space transform.
    auto afp_shader = make_afp_style_vertex_shader(device);
    hr(device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE), "disable scissor for AFP shader test clear");
    hr(device->Clear(0, nullptr, D3DCLEAR_TARGET, 0xff000000, 1.0f, 0), "clear before AFP shader test");
    const float offscreen_position[4]{4.0f, 4.0f, 4.0f, 1.0f};
    const float shader_color[4]{1.0f, 1.0f, 1.0f, 1.0f};
    hr(device->SetVertexShaderConstantF(0, offscreen_position, 1), "set clipping position shader constant");
    hr(device->SetVertexShaderConstantF(1, shader_color, 1), "set shader color constant");
    hr(device->SetTexture(0, nullptr), "clear texture for AFP shader test");
    hr(device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1), "select AFP vertex diffuse color");
    hr(device->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE), "set AFP diffuse color argument");
    hr(device->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1), "select AFP vertex alpha");
    hr(device->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE), "set AFP diffuse alpha argument");
    hr(device->SetVertexShader(afp_shader), "bind AFP-style vertex shader");
    hr(device->SetFVF(0x144), "select AFP screen-space FVF after vertex shader");
    IDirect3DVertexShader9* active_shader = nullptr;
    hr(device->GetVertexShader(&active_shader), "query AFP-style vertex shader after SetFVF");
    check(active_shader == afp_shader, "SetFVF retains AFP-style vertex shader binding");
    if (active_shader)
        active_shader->Release();
    hr(device->SetRenderState(D3DRS_SCISSORTESTENABLE, TRUE), "enable scissor for AFP shader quad");
    hr(device->BeginScene(), "begin AFP shader quad");
    hr(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, logical_quad, sizeof(TransformedVertex)),
       "draw AFP-style FVF 0x144 screen-space quad with vertex shader bound");
    hr(device->EndScene(), "end AFP shader quad");
    check(memcmp(logical_quad, original_quad.data(), sizeof(logical_quad)) == 0,
          "AFP-style shader draw leaves submitted text vertices unchanged");
    pixels = read_surface(device, logical, desc);
    check(main_pixel(pixels, desc, 1500, 800) == 0x00ff00 && main_pixel(pixels, desc, 1200, 800) == 0x000000,
          "bound vertex shader preserves native XYZRHW text-quad placement and clipping");
    hr(device->SetVertexShader(nullptr), "clear AFP-style vertex shader after test");
    afp_shader->Release();

    afp_font_projection_test(device, logical, desc);

    // Two real AFP paths use the 20-byte XYZRHW + diffuse FVF 0x44.
    struct TransformedColorVertex {
        float x, y, z, rhw;
        D3DCOLOR color;
    };
    static_assert(sizeof(TransformedColorVertex) == 20);
    const TransformedColorVertex logical_triangle[]{{2200.5f, 1000.5f, 0.5f, 1.0f, 0xff00ff00},
                                                    {2600.5f, 1000.5f, 0.5f, 1.0f, 0xff00ff00},
                                                    {2200.5f, 1400.5f, 0.5f, 1.0f, 0xff00ff00}};
    const TransformedColorVertex logical_line[]{{2800.5f, 1800.5f, 0.5f, 1.0f, 0xffffff00},
                                                {3400.5f, 1800.5f, 0.5f, 1.0f, 0xffffff00}};
    const std::vector<uint8_t> original_triangle(reinterpret_cast<const uint8_t*>(logical_triangle),
                                                 reinterpret_cast<const uint8_t*>(logical_triangle) +
                                                     sizeof(logical_triangle));
    const std::vector<uint8_t> original_line(reinterpret_cast<const uint8_t*>(logical_line),
                                             reinterpret_cast<const uint8_t*>(logical_line) + sizeof(logical_line));
    hr(device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE), "disable scissor for 20-byte geometry clear");
    hr(device->Clear(0, nullptr, D3DCLEAR_TARGET, 0xff000000, 1.0f, 0), "clear before 20-byte geometry");
    hr(device->SetRenderState(D3DRS_SCISSORTESTENABLE, TRUE), "enable scissor for 20-byte geometry");
    hr(device->SetFVF(0x44), "set game's XYZRHW diffuse FVF");
    hr(device->BeginScene(), "begin 20-byte transformed drawing");
    hr(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, logical_triangle, sizeof(TransformedColorVertex)),
       "draw 20-byte transformed triangle");
    hr(device->DrawPrimitiveUP(D3DPT_LINELIST, 1, logical_line, sizeof(TransformedColorVertex)),
       "draw 20-byte transformed line");
    hr(device->EndScene(), "end 20-byte transformed drawing");
    check(memcmp(logical_triangle, original_triangle.data(), sizeof(logical_triangle)) == 0 &&
              memcmp(logical_line, original_line.data(), sizeof(logical_line)) == 0,
          "20-byte XYZRHW scaling leaves caller vertex memory unchanged");
    pixels = read_surface(device, logical, desc);
    check(main_pixel(pixels, desc, 1150, 550) == 0x00ff00 && main_pixel(pixels, desc, 1500, 900) == 0xffff00,
          "20-byte triangle and line list map from logical to native coordinates");

    // Auxiliary targets retain their original sizes and unscaled D3D state.
    IDirect3DSurface9* auxiliary = nullptr;
    hr(device->CreateRenderTarget(320, 240, desc.Format, D3DMULTISAMPLE_NONE, 0, FALSE, &auxiliary, nullptr),
       "create auxiliary render target");
    D3DSURFACE_DESC auxiliary_desc{};
    hr(auxiliary->GetDesc(&auxiliary_desc), "describe auxiliary target");
    check(auxiliary_desc.Width == 320 && auxiliary_desc.Height == 240, "auxiliary render target size is unchanged");
    D3DVIEWPORT9 small_main_viewport{0, 0, 200, 160, 0.0f, 1.0f};
    hr(device->SetViewport(&small_main_viewport), "reduce viewport before binding auxiliary target");
    hr(device->SetRenderTarget(0, auxiliary), "bind auxiliary target");
    D3DVIEWPORT9 auxiliary_viewport{10, 12, 120, 80, 0.0f, 1.0f};
    hr(device->SetViewport(&auxiliary_viewport), "set auxiliary viewport");
    RECT auxiliary_scissor{4, 6, 200, 180};
    hr(device->SetScissorRect(&auxiliary_scissor), "set auxiliary scissor");
    hr(device->GetViewport(&observed_viewport), "get auxiliary viewport");
    hr(device->GetScissorRect(&observed_scissor), "get auxiliary scissor");
    check(observed_viewport.X == auxiliary_viewport.X && observed_viewport.Y == auxiliary_viewport.Y &&
              observed_viewport.Width == auxiliary_viewport.Width &&
              observed_viewport.Height == auxiliary_viewport.Height,
          "auxiliary viewport remains unscaled");
    check(memcmp(&auxiliary_scissor, &observed_scissor, sizeof(auxiliary_scissor)) == 0,
          "auxiliary scissor remains unscaled");
    D3DVIEWPORT9 full_auxiliary_viewport{0, 0, 320, 240, 0.0f, 1.0f};
    hr(device->SetViewport(&full_auxiliary_viewport), "restore full auxiliary viewport");
    RECT full_auxiliary_scissor{0, 0, 320, 240};
    hr(device->SetScissorRect(&full_auxiliary_scissor), "restore full auxiliary scissor");
    D3DRECT auxiliary_clear{0, 0, 320, 240};
    hr(device->Clear(1, &auxiliary_clear, D3DCLEAR_TARGET, 0xffff0000, 1.0f, 0), "clear auxiliary target");
    const TransformedVertex auxiliary_triangle[]{{40.5f, 40.5f, 0.5f, 1.0f, 0xff00ff00, 0, 0},
                                                 {180.5f, 40.5f, 0.5f, 1.0f, 0xff00ff00, 1, 0},
                                                 {40.5f, 180.5f, 0.5f, 1.0f, 0xff00ff00, 0, 1}};
    const TransformedColorVertex auxiliary_line[]{{40.5f, 30.5f, 0.5f, 1.0f, 0xffffff00},
                                                  {180.5f, 30.5f, 0.5f, 1.0f, 0xffffff00}};
    hr(device->SetFVF(0x44), "set auxiliary 20-byte XYZRHW FVF");
    hr(device->BeginScene(), "begin unscaled auxiliary line");
    hr(device->DrawPrimitiveUP(D3DPT_LINELIST, 1, auxiliary_line, sizeof(TransformedColorVertex)),
       "draw unscaled auxiliary line list");
    hr(device->EndScene(), "end unscaled auxiliary line");
    hr(device->SetFVF(0x144), "set auxiliary XYZRHW FVF");
    hr(device->BeginScene(), "begin auxiliary transformed drawing");
    hr(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, auxiliary_triangle, sizeof(TransformedVertex)),
       "draw unscaled auxiliary XYZRHW triangle");
    hr(device->EndScene(), "end auxiliary transformed drawing");
    auto auxiliary_pixels = read_surface(device, auxiliary, auxiliary_desc);
    check(physical_pixel(auxiliary_pixels, auxiliary_desc, 160, 120) == 0xff0000 &&
              physical_pixel(auxiliary_pixels, auxiliary_desc, 70, 70) == 0x00ff00 &&
              physical_pixel(auxiliary_pixels, auxiliary_desc, 80, 30) == 0xffff00,
          "auxiliary clear and 20/28-byte transformed vertices remain unscaled");
    auxiliary->Release();

    HWND auxiliary_window = CreateWindowExW(0, L"STATIC", L"gd-arena-fix auxiliary swapchain", WS_OVERLAPPEDWINDOW, 0,
                                            0, 640, 360, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    check(auxiliary_window != nullptr, "create auxiliary swapchain window");
    D3DPRESENT_PARAMETERS auxiliary_pp{};
    auxiliary_pp.BackBufferWidth = 640;
    auxiliary_pp.BackBufferHeight = 360;
    auxiliary_pp.BackBufferFormat = desc.Format;
    auxiliary_pp.BackBufferCount = 1;
    auxiliary_pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    auxiliary_pp.Windowed = TRUE;
    auxiliary_pp.hDeviceWindow = auxiliary_window;
    IDirect3DSwapChain9* auxiliary_chain = nullptr;
    hr(device->CreateAdditionalSwapChain(&auxiliary_pp, &auxiliary_chain), "create auxiliary swapchain");
    IDirect3DSurface9* auxiliary_backbuffer = nullptr;
    hr(auxiliary_chain->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &auxiliary_backbuffer),
       "get auxiliary swapchain backbuffer");
    D3DSURFACE_DESC auxiliary_backbuffer_desc{};
    hr(auxiliary_backbuffer->GetDesc(&auxiliary_backbuffer_desc), "describe auxiliary swapchain backbuffer");
    check(auxiliary_backbuffer_desc.Width == 640 && auxiliary_backbuffer_desc.Height == 360,
          "auxiliary swapchain dimensions remain unchanged");
    hr(device->SetRenderTarget(0, auxiliary_backbuffer), "bind auxiliary swapchain backbuffer");
    D3DVIEWPORT9 auxiliary_chain_viewport{10, 12, 120, 80, 0.0f, 1.0f};
    hr(device->SetViewport(&auxiliary_chain_viewport), "set auxiliary swapchain viewport");
    hr(device->GetViewport(&observed_viewport), "get auxiliary swapchain viewport");
    check(observed_viewport.X == auxiliary_chain_viewport.X && observed_viewport.Y == auxiliary_chain_viewport.Y &&
              observed_viewport.Width == auxiliary_chain_viewport.Width &&
              observed_viewport.Height == auxiliary_chain_viewport.Height,
          "auxiliary swapchain viewport remains unscaled");
    auxiliary_backbuffer->Release();
    auxiliary_chain->Release();
    DestroyWindow(auxiliary_window);

    hr(device->SetRenderTarget(0, logical), "restore native canvas after auxiliary target");
    hr(device->GetViewport(&observed_viewport), "get viewport after rebinding native canvas");
    hr(device->GetScissorRect(&observed_scissor), "get scissor after rebinding native canvas");
    check(observed_viewport.X == 0 && observed_viewport.Y == 0 && observed_viewport.Width == 3840 &&
              observed_viewport.Height == 2160,
          "rebinding native canvas restores its full logical viewport after auxiliary target");
    check(observed_scissor.left == 0 && observed_scissor.top == 0 && observed_scissor.right == 3840 &&
              observed_scissor.bottom == 2160,
          "rebinding native canvas restores its full logical scissor after auxiliary target");
    hr(device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE), "disable scissor test");
    check(gd::compose(), "compose native canvas to physical output");
    auto physical = gd::physical_backbuffer();
    check(physical != nullptr, "native physical backbuffer available");
    D3DSURFACE_DESC physical_desc{};
    hr(physical->GetDesc(&physical_desc), "describe native physical output");
    check(physical_desc.Width == output_width && physical_desc.Height == output_height,
          "native output retains the requested dimensions");
    const auto physical_pixels = read_surface(device, physical, physical_desc);
    check(physical_pixels == pixels, "native composition copies the complete main canvas without auxiliary leakage");
    hr(device->ColorFill(physical, nullptr, 0xffff0000), "diagnostic snapshot solid red");
    check(gd::save_surface_bmp(device, physical, L"diagnostic-test.bmp"), "save diagnostic BMP");
    {
        std::ifstream bmp("diagnostic-test.bmp", std::ios::binary);
        BITMAPFILEHEADER header{};
        BITMAPINFOHEADER info{};
        unsigned char first_pixel[3]{};
        bmp.read(reinterpret_cast<char*>(&header), sizeof(header));
        bmp.read(reinterpret_cast<char*>(&info), sizeof(info));
        bmp.read(reinterpret_cast<char*>(first_pixel), sizeof(first_pixel));
        check(header.bfType == 0x4d42 && info.biWidth == LONG(output_width) && info.biHeight == -LONG(output_height) &&
                  info.biBitCount == 24,
              "capture BMP dimensions and orientation match selected output");
        check(first_pixel[0] == 0 && first_pixel[1] == 0 && first_pixel[2] == 255,
              "capture BMP stores BGR red and ignores alpha");
    }
    physical->Release();
}
static void background_upload_test(IDirect3DDevice9Ex* device) {
    using Microsoft::WRL::ComPtr;
    gd::backgrounds::FrameUpload upload;
    gd::backgrounds::Frame frame;
    check(upload.upload(device, frame) == E_INVALIDARG && !upload.get(), "empty background rejected");
    for (unsigned width : {1920u, 161u}) {
        frame.width = width;
        frame.height = width * 9 / 16;
        frame.pixels.resize(size_t(width) * frame.height * 4);
        ComPtr<IDirect3DSurface9> target;
        hr(device->CreateRenderTarget(width, frame.height, D3DFMT_X8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &target,
                                      nullptr),
           "background test target");
        for (unsigned i = 0; i < 8; ++i) {
            // Exercise two full turns of the upload buffers and a padded row pitch.
            const auto color = uint8_t(20 + i * 25);
            std::fill(frame.pixels.begin(), frame.pixels.end(), color);
            frame.pixels[frame.pixels.size() - 4] = 0xee;
            hr(upload.upload(device, frame), "upload background frame");
            ComPtr<IDirect3DSurface9> source;
            hr(upload.get()->GetSurfaceLevel(0, &source), "background texture level");
            D3DSURFACE_DESC desc{};
            hr(source->GetDesc(&desc), "background texture descriptor");
            check(desc.Width == width && desc.Height == frame.height && desc.Pool == D3DPOOL_DEFAULT &&
                      !(desc.Usage & D3DUSAGE_DYNAMIC),
                  "background display texture follows frame dimensions");
            hr(device->StretchRect(source.Get(), nullptr, target.Get(), nullptr, D3DTEXF_LINEAR), "copy background");
            if (i == 0 || i == 7) {
                const auto pixels = read_surface(device, target.Get(), desc);
                check((pixels.front() & 0xffffff) == color * 0x010101u && (pixels.back() & 0xff) == 0xee,
                      "background readback matches current frame and last pixel");
            }
        }
    }
    upload = {};
    check(!upload.get(), "background releases display texture");
    puts("PASS: staged background upload, buffer reuse, resize and readback");
}
static void scaling_test(IDirect3DDevice9Ex* device) {
    IDirect3DSurface9* logical = nullptr;
    hr(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &logical), "logical backbuffer");
    D3DSURFACE_DESC desc{};
    hr(logical->GetDesc(&desc), "logical description");
    check(desc.Width == output_width && desc.Height == output_height,
          "main canvas has requested native output dimensions");
    IDirect3DSwapChain9* chain = nullptr;
    hr(device->GetSwapChain(0, &chain), "get main swapchain");
    IDirect3DSurface9* chain_surface = nullptr;
    hr(chain->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &chain_surface), "swapchain canvas");
    check(chain_surface == logical, "device and swapchain return same logical canvas");
    chain_surface->Release();
    chain->Release();
    main_canvas_test(device, logical, desc);
    logical->Release();
    puts("PASS: native output projection, clipping, state blocks, BMP, and auxiliary target isolation");
}
static void direct_backbuffer_present_test(IDirect3DDevice9Ex* device, D3DSWAPEFFECT expected_effect,
                                           UINT expected_backbuffer_count) {
    IDirect3DSwapChain9* chain = nullptr;
    hr(device->GetSwapChain(0, &chain), "get main direct swapchain");
    D3DPRESENT_PARAMETERS parameters{};
    hr(chain->GetPresentParameters(&parameters), "get effective direct swapchain parameters");
    check(parameters.SwapEffect == expected_effect && parameters.BackBufferCount == expected_backbuffer_count &&
              parameters.BackBufferWidth == output_width && parameters.BackBufferHeight == output_height &&
              parameters.MultiSampleType == D3DMULTISAMPLE_NONE,
          "direct path fixture uses its native-size swap effect with non-MSAA buffers");
    chain->Release();

    IDirect3DSurface9* canvas = nullptr;
    hr(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &canvas), "get direct native canvas before present loop");
    check(canvas != nullptr, "direct native canvas exists");
    IDirect3DSurface9* physical = gd::physical_backbuffer();
    check(physical != nullptr, "direct physical backbuffer exists");
    const auto canvas_identity = com_identity(canvas);
    check(canvas_identity != 0 && canvas_identity == com_identity(physical),
          "native direct canvas is the original physical backbuffer");
    D3DSURFACE_DESC desc{};
    hr(canvas->GetDesc(&desc), "describe direct canvas");
    D3DSURFACE_DESC physical_desc{};
    hr(physical->GetDesc(&physical_desc), "describe direct physical backbuffer");
    check(desc.Width == output_width && desc.Height == output_height && physical_desc.Width == desc.Width &&
              physical_desc.Height == desc.Height,
          "direct canvas and physical backbuffer retain requested dimensions");

    IDirect3DSurface9* auxiliary = nullptr;
    hr(device->CreateRenderTarget(320, 240, desc.Format, D3DMULTISAMPLE_NONE, 0, FALSE, &auxiliary, nullptr),
       "create compose-isolation target for direct backbuffer");
    hr(device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE), "disable scissor for full direct-frame clears");
    static constexpr D3DCOLOR frame_colors[]{0xff17391f, 0xff542073, 0xffa34119, 0xff206da8,
                                             0xff8f7412, 0xff3b8a66, 0xff80409e, 0xffc25e31};
    constexpr D3DCOLOR auxiliary_color = 0xff2c4d91;
    for (unsigned cycle = 0; cycle < std::size(frame_colors); ++cycle) {
        hr(device->SetRenderTarget(0, canvas), "bind direct game canvas before frame clear");
        D3DVIEWPORT9 logical_viewport{0, 0, 3840, 2160, 0.0f, 1.0f};
        hr(device->SetViewport(&logical_viewport), "set logical viewport for direct full-frame clear");
        hr(device->Clear(0, nullptr, D3DCLEAR_TARGET, frame_colors[cycle], 1.0f, 0),
           "clear direct canvas to unique cycle color");
        const auto pixels = read_surface(device, canvas, desc);
        check(std::all_of(
                  pixels.begin(), pixels.end(),
                  [color = frame_colors[cycle] & 0xffffff](uint32_t value) { return (value & 0xffffff) == color; }),
              "cached direct canvas contains the expected full-frame cycle color");
        const auto physical_pixels = read_surface(device, physical, physical_desc);
        check(physical_pixels == pixels, "physical backbuffer exposes the same full-frame direct canvas pixels");

        // Composition may occur while an auxiliary target is current after the
        // game's main canvas has already finished rendering.
        hr(device->SetRenderTarget(0, auxiliary), "bind auxiliary target before direct compose");
        hr(device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE), "disable scissor on auxiliary compose target");
        hr(device->Clear(0, nullptr, D3DCLEAR_TARGET, auxiliary_color, 1.0f, 0),
           "paint auxiliary sentinel before direct compose");
        check(gd::compose(), "direct compose succeeds while auxiliary target is bound");
        IDirect3DSurface9* bound = nullptr;
        hr(device->GetRenderTarget(0, &bound), "query target after direct compose");
        check(com_identity(bound) == com_identity(auxiliary), "direct compose leaves auxiliary target bound");
        bound->Release();
        D3DSURFACE_DESC auxiliary_desc{};
        hr(auxiliary->GetDesc(&auxiliary_desc), "describe direct compose-isolation target");
        const auto auxiliary_pixels = read_surface(device, auxiliary, auxiliary_desc);
        check(std::all_of(auxiliary_pixels.begin(), auxiliary_pixels.end(),
                          [](uint32_t value) { return (value & 0xffffff) == (auxiliary_color & 0xffffff); }),
              "direct compose does not overwrite the auxiliary target");

        hr(device->SetRenderTarget(0, canvas), "restore direct canvas before PresentEx");
        IDirect3DSurface9* physical_before_present = gd::physical_backbuffer();
        check(physical_before_present != nullptr && com_identity(physical_before_present) == canvas_identity,
              "cached direct canvas identity remains the physical backbuffer before PresentEx");
        physical_before_present->Release();
        hr(device->PresentEx(nullptr, nullptr, nullptr, nullptr, 0), "present direct backbuffer cycle");

        IDirect3DSurface9* current = nullptr;
        hr(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &current), "get direct canvas after PresentEx");
        check(com_identity(current) == canvas_identity, "cached direct canvas remains current after PresentEx");
        current->Release();
        IDirect3DSurface9* current_physical = gd::physical_backbuffer();
        check(current_physical != nullptr && com_identity(current_physical) == canvas_identity,
              "physical backbuffer identity is stable across PresentEx");
        current_physical->Release();
    }
    hr(device->SetRenderTarget(0, canvas), "restore direct canvas after present cycles");
    auxiliary->Release();
    physical->Release();
    canvas->Release();
    puts("PASS: direct backbuffer identity and alternating frame colors across PresentEx");
}
// ---- output routing fixtures -------------------------------------------
// Verifies the native seams, the relocated role table/vector contract and the
// single installation transaction against the supported image.
static void routing_seam_fixture() {
    const auto& profile = gd::target::get();
    const auto& routing = profile.routing;
    const auto* base = reinterpret_cast<const uint8_t*>(gd::game);
    // at() must relocate with the image base (ASLR) instead of using preferred
    // VAs directly.
    check(gd::at(routing.window_topology_return) == base + (routing.window_topology_return - profile.preferred_base),
          "preferred addresses are relocated through the image base");
    check(memcmp(gd::at(routing.window_literal), "-WINDOW", sizeof("-WINDOW")) == 0, "native -WINDOW literal");
    check(gd::import_ordinal(gd::game, "avs2-core.dll", routing.window_query_ordinal) ==
              reinterpret_cast<void**>(gd::at(routing.window_query_import)),
          "avs2 option query lives at the verified import slot");
    const uintptr_t calls[] = {routing.window_topology_call, routing.window_style_call};
    const uintptr_t returns[] = {routing.window_topology_return, routing.window_style_return};
    for (unsigned index = 0; index < 2; ++index) {
        const auto* call = static_cast<const uint8_t*>(gd::at(calls[index]));
        check(call[0] == 0xff && call[1] == 0x15, "window query call site is an indirect call");
        int32_t offset = 0;
        memcpy(&offset, call + 2, sizeof(offset));
        check(reinterpret_cast<uintptr_t>(call + 6) + offset ==
                  reinterpret_cast<uintptr_t>(gd::at(routing.window_query_import)),
              "window query call site uses the option import");
        check(returns[index] == calls[index] + 6, "window query return address follows its call");
    }
    for (const auto* site : {&routing.window_topology_branch, &routing.window_style_branch})
        check(memcmp(gd::at(site->address), site->signature.storage.data(), site->signature.length) == 0,
              "window query guard instructions match the profile");
    // The literal is used by exactly the two verified lea rdx sites across the
    // whole text section.
    const auto* nt =
        reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    check(nt->Signature == IMAGE_NT_SIGNATURE, "isolated image headers");
    auto section = IMAGE_FIRST_SECTION(nt);
    unsigned literal_sites = 0;
    for (unsigned index = 0; index < nt->FileHeader.NumberOfSections; ++index, ++section) {
        if (memcmp(section->Name, ".text", 5) != 0)
            continue;
        const auto* code = base + section->VirtualAddress;
        const size_t size = section->Misc.VirtualSize;
        for (size_t offset = 0; offset + 7 < size; ++offset) {
            if (code[offset] != 0x48 || code[offset + 1] != 0x8d || code[offset + 2] != 0x15)
                continue;
            int32_t relative = 0;
            memcpy(&relative, code + offset + 3, sizeof(relative));
            if (reinterpret_cast<uintptr_t>(code + offset + 7) + relative !=
                reinterpret_cast<uintptr_t>(gd::at(routing.window_literal)))
                continue;
            ++literal_sites;
            const uintptr_t site = reinterpret_cast<uintptr_t>(code + offset);
            check(site == reinterpret_cast<uintptr_t>(gd::at(calls[0])) - 14 ||
                      site == reinterpret_cast<uintptr_t>(gd::at(calls[1])) - 14,
                  "only the two verified call sites reference the -WINDOW literal");
        }
    }
    check(literal_sites == 2, "exactly two -WINDOW literal users");
    // The auxiliary-chain rejection depends on the acquisition calling
    // GetSwapChain (vtable slot 0x70) on the game device object.
    const auto* get_swapchain = static_cast<const uint8_t*>(gd::at(routing.acquire_get_swapchain_return)) - 3;
    check(get_swapchain[0] == 0xff && get_swapchain[1] == 0x50 && get_swapchain[2] == 0x70,
          "acquisition GetSwapChain is the verified vtable call");
    const auto* device_load = static_cast<const uint8_t*>(gd::at(routing.acquire_get_swapchain_return)) - 21;
    check(device_load[0] == 0x48 && device_load[1] == 0x8b && device_load[2] == 0x0d,
          "acquisition loads the game device object before GetSwapChain");
    int32_t device_offset = 0;
    memcpy(&device_offset, device_load + 3, sizeof(device_offset));
    check(reinterpret_cast<uintptr_t>(device_load + 7) + device_offset ==
              reinterpret_cast<uintptr_t>(gd::at(routing.device_object)),
          "acquisition GetSwapChain targets the game device object");
    check(memcmp(gd::at(routing.input_wndproc.address), routing.input_wndproc.signature.storage.data(),
                 routing.input_wndproc.signature.length) == 0,
          "routed input handler signature");
    check(memcmp(gd::at(routing.acquire.address), routing.acquire.signature.storage.data(),
                 routing.acquire.signature.length) == 0,
          "native source acquisition signature");
    check(memcmp(gd::at(routing.output_init.address), routing.output_init.signature.storage.data(),
                 routing.output_init.signature.length) == 0,
          "native output initialisation signature");
    puts("PASS: routed -WINDOW bootstrap (relocated return sites, exact literal, import slot, single-literal scan) "
         "and acquisition device-object guard");
}
static void routing_bootstrap_fixture() {
    // Executed regression for the relocated -WINDOW filter: the literal and the
    // caller must be compared as runtime addresses, never as preferred VAs.
    const auto& routing = gd::target::get().routing;
    gd::routing::configure_window_option(routing.window_literal, routing.window_topology_return,
                                         routing.window_style_return);
    check(gd::routing::window_option_configured(), "window option bootstrap is configured");
    const auto* literal = static_cast<const char*>(gd::at(routing.window_literal));
    check(gd::routing::authorize_window_option(literal,
                                               reinterpret_cast<uintptr_t>(gd::at(routing.window_topology_return))),
          "primary call site with the relocated literal is authorized");
    check(
        gd::routing::authorize_window_option(literal, reinterpret_cast<uintptr_t>(gd::at(routing.window_style_return))),
        "window-style call site with the relocated literal is authorized");
    check(!gd::routing::authorize_window_option(
              literal, reinterpret_cast<uintptr_t>(gd::at(routing.window_topology_return)) + 1),
          "an unrelated return address is rejected");
    check(!gd::routing::authorize_window_option(reinterpret_cast<const char*>(routing.window_literal),
                                                reinterpret_cast<uintptr_t>(gd::at(routing.window_topology_return))),
          "a preferred VA instead of the relocated literal is rejected (ASLR regression)");
    check(!gd::routing::authorize_window_option(static_cast<const char*>(gd::at(routing.window_query_import)),
                                                reinterpret_cast<uintptr_t>(gd::at(routing.window_topology_return))),
          "a different in-image pointer is rejected without dereferencing it");
    check(gd::routing::image_contains(literal), "image range accepts the literal");
    check(!gd::routing::image_contains(nullptr), "null is not in the image");
    int stack_value = 0;
    check(!gd::routing::image_contains(&stack_value), "stack addresses are outside the image");
    gd::routing::clear_window_option();
    check(!gd::routing::window_option_configured(), "bootstrap can be cleared on failure");
    check(!gd::routing::authorize_window_option(literal,
                                                reinterpret_cast<uintptr_t>(gd::at(routing.window_topology_return))),
          "cleared bootstrap authorizes nothing");
    puts("PASS: relocated -WINDOW literal and caller matching (ASLR regression with an executed filter)");
}
static void routing_record_fixture() {
    const auto& routing = gd::target::get().routing;
    auto* table_global = static_cast<uint8_t*>(gd::at(routing.role_table));
    auto* vector_global = static_cast<uint8_t*>(gd::at(routing.record_vector));
    auto* count_global = static_cast<uint8_t*>(gd::at(routing.record_count));
    check(VirtualAlloc(table_global, 16, MEM_COMMIT, PAGE_READWRITE) != nullptr, "commit isolated role table slot");
    check(VirtualAlloc(vector_global, 24, MEM_COMMIT, PAGE_READWRITE) != nullptr, "commit isolated vector slot");
    check(VirtualAlloc(count_global, 4, MEM_COMMIT, PAGE_READWRITE) != nullptr, "commit isolated count");
    auto* table = static_cast<int*>(VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    auto* records = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_RESERVE, PAGE_READWRITE));
    auto* wrappers = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_RESERVE, PAGE_READWRITE));
    check(table && records && wrappers, "allocate relocated role table fixture");
    check(VirtualAlloc(records, 4096, MEM_COMMIT, PAGE_READWRITE) != nullptr, "commit records");
    check(VirtualAlloc(wrappers, 4096, MEM_COMMIT, PAGE_READWRITE) != nullptr, "commit wrappers");
    *reinterpret_cast<int**>(table_global) = table;
    for (unsigned role = 0; role < 4; ++role)
        table[role] = int(role);
    *reinterpret_cast<uint8_t**>(vector_global) = records; // vector object: begin, end, capacity
    auto* vector_object = records;
    auto* record_data = records + 64;
    *reinterpret_cast<uint8_t**>(vector_object + 0) = record_data;
    *reinterpret_cast<uint8_t**>(vector_object + 8) = record_data + 4 * 56;
    *reinterpret_cast<uint8_t**>(vector_object + 16) = record_data + 4 * 56;
    *reinterpret_cast<unsigned*>(count_global) = 4;
    for (unsigned slot = 0; slot < 4; ++slot) {
        auto* record = record_data + slot * 56;
        auto* wrapper = wrappers + slot * 64;
        *reinterpret_cast<uint8_t**>(record + 16) = wrapper;
        *reinterpret_cast<void**>(wrapper + 16) = reinterpret_cast<void*>(uintptr_t(0x1000 + slot));
    }
    std::string error;
    check(gd::routing::detail::validate_role_table(error), "relocated four-slot role table validates");
    std::array<IDirect3DSurface9*, gd::routing::role_count> sources{};
    check(gd::routing::detail::read_game_sources(sources, error), "relocated sources resolve");
    for (unsigned role = 0; role < 4; ++role)
        check(sources[role] == reinterpret_cast<IDirect3DSurface9*>(uintptr_t(0x1000 + role)),
              "role resolves through slot to record to native surface");
    // Slot 1 re-mapped onto slot 0: the mapping no longer addresses the right
    // native role, so routing must refuse rather than present partial data.
    table[0] = 0;
    table[1] = 0;
    check(!gd::routing::detail::validate_role_table(error), "duplicate role slots are rejected");
    table[1] = 1;
    table[2] = 7;
    check(!gd::routing::detail::validate_role_table(error), "out-of-range role slot is rejected");
    table[2] = 2;
    table[3] = 4; // 4 means "role absent"; routed mode needs all four roles
    check(!gd::routing::detail::validate_role_table(error), "a missing native role is rejected");
    table[3] = 3;
    *reinterpret_cast<unsigned*>(count_global) = 0;
    check(!gd::routing::detail::validate_role_table(error), "empty slot count is rejected");
    *reinterpret_cast<unsigned*>(count_global) = 4;
    const auto end = *reinterpret_cast<uint8_t**>(vector_object + 8);
    *reinterpret_cast<uint8_t**>(vector_object + 8) = end + 56;
    check(!gd::routing::detail::validate_role_table(error), "record vector bounds must match the slot count");
    *reinterpret_cast<uint8_t**>(vector_object + 8) = end;
    *reinterpret_cast<int**>(table_global) = nullptr;
    check(!gd::routing::detail::validate_role_table(error), "unpublished role table is rejected");
    *reinterpret_cast<int**>(table_global) = table;
    check(gd::routing::detail::validate_role_table(error), "restored fixture validates again");
    VirtualFree(table, 0, MEM_RELEASE);
    VirtualFree(records, 0, MEM_RELEASE);
    VirtualFree(wrappers, 0, MEM_RELEASE);
    puts("PASS: relocated role table/vector fixture, role->slot->record->surface mapping and malformed-bounds "
         "rejection");
}
static void routing_transaction_fixture() {
    // A failing extra hook must roll back the whole installation: no timing
    // patch and no routing hook may remain.
    const auto& profile = gd::target::get();
    // The presented function is already hooked by the transaction itself, so a
    // second registration for the same target fails deterministically.
    gd::set_transaction_hooks({{gd::at(profile.present.address), reinterpret_cast<void*>(&gd::compose), nullptr}});
    bool rejected = false;
    try {
        gd::install_timing_and_present();
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    gd::set_transaction_hooks({});
    check(rejected, "an unusable routed hook rolls the installation transaction back");
    for (const auto* site : {&profile.present, &profile.frame, &profile.audio, &profile.song_filter})
        check(memcmp(gd::at(site->address), site->signature.storage.data(), site->signature.length) == 0,
              "rollback leaves every native site untouched");
    puts("PASS: routed hooks join the single installation transaction and a failure leaves no patch behind");
}
static void routing_hook_request_fixture() {
    // A routed configuration must produce exactly the two verified seam hooks,
    // and a corrupted seam must be rejected before anything is mutated.
    wchar_t directory[MAX_PATH]{}, path[MAX_PATH]{};
    check(GetTempPathW(MAX_PATH, directory) > 0, "temporary directory for routing fixture");
    check(GetTempFileNameW(directory, L"gdh", 0, path) != 0, "temporary routed INI");
    WritePrivateProfileStringW(L"outputs", L"Enabled", L"1", path);
    WritePrivateProfileStringW(L"outputs", L"MissingMonitor", L"disable", path);
    WritePrivateProfileStringW(L"output.main", L"Enabled", L"1", path);
    WritePrivateProfileStringW(L"output.main", L"Monitor", L"primary", path);
    check(gd::routing::load(path), "routed configuration loads against the supported image");
    DeleteFileW(path);
    const auto requests = gd::routing::hook_requests();
    check(requests.size() == 4, "acquisition, output-init, input handler and release hooks are registered");
    const auto& routing = gd::target::get().routing;
    check(requests[0].target == gd::at(routing.acquire.address) &&
              requests[1].target == gd::at(routing.output_init.address) &&
              requests[2].target == gd::at(routing.input_wndproc.address) &&
              requests[3].target == gd::at(routing.release_presentation.address),
          "registered hooks target the verified native seams");
    for (uintptr_t va : {routing.acquire.address, routing.output_init.address, routing.input_wndproc.address,
                         routing.release_presentation.address}) {
        auto* byte = static_cast<uint8_t*>(gd::at(va));
        *byte ^= 1;
        bool rejected = false;
        try {
            (void)gd::routing::hook_requests();
        } catch (const std::runtime_error&) {
            rejected = true;
        }
        *byte ^= 1;
        check(rejected, "corrupted routed seam rejects installation before any mutation");
    }
    check(gd::routing::hook_requests().size() == 4, "restored seams validate again");
    puts("PASS: routed hook requests (four verified seams, corruption rejected before mutation)");
}
static void routing_source_contract_fixture() {
    // The native output initialisation publishes the same client-derived size
    // into the presentation parameters and the 56-byte record. The production
    // contract must restore both and hide only disabled output windows.
    const auto& routing = gd::target::get().routing;
    auto* table_global = static_cast<uint8_t*>(gd::at(routing.role_table));
    auto* vector_global = static_cast<uint8_t*>(gd::at(routing.record_vector));
    auto* count_global = static_cast<uint8_t*>(gd::at(routing.record_count));
    check(VirtualAlloc(table_global, 16, MEM_COMMIT, PAGE_READWRITE) != nullptr, "commit contract table slot");
    check(VirtualAlloc(vector_global, 24, MEM_COMMIT, PAGE_READWRITE) != nullptr, "commit contract vector slot");
    check(VirtualAlloc(count_global, 4, MEM_COMMIT, PAGE_READWRITE) != nullptr, "commit contract count");
    auto* table = static_cast<int*>(VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    auto* records = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    check(table && records, "allocate contract fixture storage");
    for (unsigned role = 0; role < 4; ++role)
        table[role] = int(role);
    *reinterpret_cast<int**>(table_global) = table;
    *reinterpret_cast<uint8_t**>(vector_global) = records;
    *reinterpret_cast<uint8_t**>(records + 0) = records + 64;
    *reinterpret_cast<uint8_t**>(records + 8) = records + 64 + 4 * 56;
    *reinterpret_cast<uint8_t**>(records + 16) = records + 64 + 4 * 56;
    *reinterpret_cast<unsigned*>(count_global) = 4;
    HWND native = CreateWindowExW(0, L"STATIC", L"clamped native output", WS_POPUP | WS_VISIBLE, 0, 0, 64, 64, nullptr,
                                  nullptr, GetModuleHandleW(nullptr), nullptr);
    check(native != nullptr, "clamped native window");
    auto* first = records + 64;
    *reinterpret_cast<HWND*>(first + 0) = native;
    *reinterpret_cast<unsigned*>(first + 32) = 1280;
    *reinterpret_cast<unsigned*>(first + 36) = 720;
    // Native output initialisation grows the vector one slot at a time while
    // the global count is already four: every incremental step must still be
    // corrected without hiding the enabled main window.
    const unsigned expected_widths[4] = {3840, 1080, 1080, 800};
    const unsigned expected_heights[4] = {2160, 1920, 1920, 1280};
    for (unsigned slot = 0; slot < 4; ++slot) {
        *reinterpret_cast<uint8_t**>(records + 8) = records + 64 + (slot + 1) * 56;
        D3DPRESENT_PARAMETERS incremental{};
        incremental.BackBufferWidth = 1280;
        incremental.BackBufferHeight = 720;
        incremental.Windowed = TRUE;
        gd::routing::detail::apply_source_contract(reinterpret_cast<int64_t>(&incremental), int(slot));
        check(incremental.BackBufferWidth == expected_widths[slot] &&
                  incremental.BackBufferHeight == expected_heights[slot],
              "incremental output-init restores the logical size for every slot");
        check(*reinterpret_cast<unsigned*>(records + 64 + slot * 56 + 32) == expected_widths[slot] &&
                  *reinterpret_cast<unsigned*>(records + 64 + slot * 56 + 36) == expected_heights[slot],
              "incremental output-init publishes the logical record size");
    }
    *reinterpret_cast<uint8_t**>(records + 8) = records + 64 + 4 * 56;
    D3DPRESENT_PARAMETERS parameters{};
    parameters.BackBufferWidth = 1280;
    parameters.BackBufferHeight = 720;
    parameters.Windowed = TRUE;
    gd::routing::detail::apply_source_contract(reinterpret_cast<int64_t>(&parameters), 0);
    check(parameters.BackBufferWidth == 3840 && parameters.BackBufferHeight == 2160,
          "main source parameters keep the 3840x2160 logical size");
    check(*reinterpret_cast<unsigned*>(first + 32) == 3840 && *reinterpret_cast<unsigned*>(first + 36) == 2160,
          "record dimensions agree with the presentation parameters");
    check(IsWindowVisible(native) != FALSE, "enabled main window remains available for presentation");
    HWND disabled = CreateWindowExW(0, L"STATIC", L"disabled output", WS_POPUP | WS_VISIBLE, 0, 0, 64, 64, nullptr,
                                    nullptr, GetModuleHandleW(nullptr), nullptr);
    check(disabled != nullptr && IsWindowVisible(disabled), "disabled role has a visible window before routing");
    *reinterpret_cast<HWND*>(records + 64 + 56) = disabled;
    parameters.BackBufferWidth = 1280;
    parameters.BackBufferHeight = 720;
    gd::routing::detail::apply_source_contract(reinterpret_cast<int64_t>(&parameters), 1);
    check(!IsWindowVisible(disabled), "disabled left output window is hidden");
    DestroyWindow(disabled);
    check(parameters.BackBufferWidth == 1080 && parameters.BackBufferHeight == 1920,
          "left source parameters keep the 1080x1920 logical size");
    check(*reinterpret_cast<unsigned*>(records + 64 + 56 + 32) == 1080 &&
              *reinterpret_cast<unsigned*>(records + 64 + 56 + 36) == 1920,
          "left record dimensions follow the logical size");
    parameters.BackBufferWidth = 800;
    parameters.BackBufferHeight = 1280;
    gd::routing::detail::apply_source_contract(reinterpret_cast<int64_t>(&parameters), 3);
    check(parameters.BackBufferWidth == 800 && parameters.BackBufferHeight == 1280,
          "correct touch parameters are untouched");
    DestroyWindow(native);
    VirtualFree(table, 0, MEM_RELEASE);
    VirtualFree(records, 0, MEM_RELEASE);
    puts("PASS: routed output dimensions and enabled/disabled native window visibility");
}
static void routing_auxiliary_chain_fixture() {
    // Production predicate for the auxiliary GetSwapChain denial.
    const auto& routing = gd::target::get().routing;
    const uintptr_t acquire = reinterpret_cast<uintptr_t>(gd::at(routing.acquire_get_swapchain_return));
    check(!gd::routing::reject_auxiliary_chain(acquire, 1), "legacy mode forwards every GetSwapChain");
    gd::routing::on_hooks_enabled();
    check(gd::routing::routed_mode(), "routed mode is active for the guard fixture");
    check(gd::routing::reject_auxiliary_chain(acquire, 1), "verified acquisition caller index>0 is denied");
    check(gd::routing::reject_auxiliary_chain(acquire, 2), "every auxiliary index is denied for that caller");
    check(!gd::routing::reject_auxiliary_chain(acquire, 0), "the primary chain is never denied");
    check(!gd::routing::reject_auxiliary_chain(acquire + 1, 1), "a non-native caller is forwarded");
    HWND game_like = CreateWindowExW(0, L"STATIC", L"game-like window", WS_POPUP, 0, 0, 32, 32, nullptr, nullptr,
                                     GetModuleHandleW(nullptr), nullptr);
    check(game_like != nullptr, "game-like window");
    gd::routing::set_game_window(game_like);
    gd::routing::on_before_release();
    check(gd::routing::game_window() == nullptr, "release clears the cached native window");
    gd::routing::on_before_release();
    check(gd::routing::game_window() == nullptr, "release teardown is idempotent");
    DestroyWindow(game_like);
    puts("PASS: auxiliary-chain guard (verified caller only, index 0 and non-native callers forwarded) and release "
         "teardown clears native window state");
}

// ---- routed per-side Live2D draw gate ----------------------------------
// The proven dataflow is saved_characters[0] -> placements 1/3 -> render group
// 1 -> left screen and saved_characters[1] -> placements 2/5 -> render group 2
// -> right screen; group 0 is the main screen, group 3 the touch panel and
// groups 4/5 the two compose canvases. Each group draws through one callback
// thunk, so gating a side makes exactly one thunk return without drawing.
struct RouteSpec {
    const wchar_t* enabled;
    const wchar_t* render_live2d; // nullptr keeps the key absent
};
struct Selection {
    bool left_thunk = false, right_thunk = false, left_composite = false, right_composite = false;
    unsigned guards = 0, other = 0, total = 0;
};
static void write_route_section(const wchar_t* path, const wchar_t* section, const RouteSpec& spec) {
    WritePrivateProfileStringW(section, L"Enabled", spec.enabled, path);
    if (wcscmp(spec.enabled, L"1") != 0)
        return;
    WritePrivateProfileStringW(section, L"Monitor", L"primary", path);
    if (spec.render_live2d)
        WritePrivateProfileStringW(section, L"RenderLive2D", spec.render_live2d, path);
}
static std::wstring routed_ini(const RouteSpec& left, const RouteSpec& right) {
    wchar_t directory[MAX_PATH]{}, path[MAX_PATH]{};
    check(GetTempPathW(MAX_PATH, directory) > 0, "temporary directory for the routed Live2D fixture");
    check(GetTempFileNameW(directory, L"gdl", 0, path) != 0, "temporary routed INI");
    WritePrivateProfileStringW(L"outputs", L"Enabled", L"1", path);
    WritePrivateProfileStringW(L"outputs", L"MissingMonitor", L"disable", path);
    WritePrivateProfileStringW(L"output.main", L"Enabled", L"1", path);
    WritePrivateProfileStringW(L"output.main", L"Monitor", L"primary", path);
    write_route_section(path, L"output.left", left);
    write_route_section(path, L"output.right", right);
    return path;
}
static Selection selection_of(const std::vector<gd::Live2DPatch>& patches) {
    const auto& profile = gd::target::get();
    Selection selection;
    selection.total = unsigned(patches.size());
    for (const auto& patch : patches) {
        const auto same = [&patch](const gd::target::Patch& site) {
            return patch.address == site.address && patch.after == site.after.copy() &&
                   patch.before == site.before.copy();
        };
        if (same(profile.live2d_group_left)) {
            selection.left_thunk = true;
        } else if (same(profile.live2d_group_right)) {
            selection.right_thunk = true;
        } else if (same(profile.side_copy_left) || same(profile.composite_left)) {
            selection.left_composite = true;
        } else if (same(profile.side_copy_right) || same(profile.composite_right)) {
            selection.right_composite = true;
        } else if (same(profile.live2d_screen_table_lo) || same(profile.live2d_screen_table_hi) ||
                   same(profile.live2d_group_placement1) || same(profile.live2d_group_placement2) ||
                   same(profile.live2d_group_placement3) || same(profile.live2d_group_placement5) ||
                   same(profile.live2d_group_main) || same(profile.live2d_group_touch) ||
                   same(profile.live2d_group_canvas_a) || same(profile.live2d_group_canvas_b) ||
                   same(profile.live2d_group_generic)) {
            ++selection.guards;
        } else {
            ++selection.other;
        }
    }
    return selection;
}
// Production patch selection for one routed configuration.
static Selection routed_selection(const RouteSpec& left, const RouteSpec& right, const char* what) {
    const std::wstring path = routed_ini(left, right);
    check(gd::routing::load(path.c_str()), "routed configuration loads against the supported image");
    DeleteFileW(path.c_str());
    const auto patches = gd::routed_render_patches();
    const Selection selection = selection_of(patches);
    check(selection.other == 0, what);
    const unsigned guards = selection.left_thunk || selection.right_thunk ? 11u : 0u;
    check(selection.guards == guards, "mapping guards accompany exactly the gated sides");
    const unsigned expected = guards + unsigned(selection.left_thunk) + unsigned(selection.right_thunk) +
                              2u * unsigned(selection.left_composite) + 2u * unsigned(selection.right_composite);
    check(selection.total == expected, "the routed set contains only the selected side sites");
    return selection;
}
static void routed_live2d_matrix() {
    // Both sides on: nothing is gated, no guard is required.
    {
        const auto selection = routed_selection({L"1", L"1"}, {L"1", nullptr}, "both sides on selects no side");
        check(!selection.left_thunk && !selection.right_thunk, "both sides on keeps both Live2D draws");
        check(!selection.left_composite && !selection.right_composite, "both sides on keeps both compositing paths");
        check(selection.guards == 0, "both sides on needs no mapping guard");
    }
    // Main-only default: the two configured-off sides.
    {
        const auto selection = routed_selection({L"0", nullptr}, {L"0", nullptr}, "main-only selects both sides");
        check(selection.left_thunk && selection.right_thunk, "configured-off sides gate their own draw");
        check(selection.left_composite && selection.right_composite, "configured-off sides skip their own copies");
    }
    // Left route off, right on.
    {
        const auto selection = routed_selection({L"0", nullptr}, {L"1", L"1"}, "left off selects the left side");
        check(selection.left_thunk && !selection.right_thunk, "left off gates only the left draw");
        check(selection.left_composite && !selection.right_composite, "left off skips only the left compositing");
    }
    // Right route off, left on.
    {
        const auto selection = routed_selection({L"1", L"1"}, {L"0", nullptr}, "right off selects the right side");
        check(!selection.left_thunk && selection.right_thunk, "right off gates only the right draw");
        check(!selection.left_composite && selection.right_composite, "right off skips only the right compositing");
    }
    // RenderLive2D=0 while both routes stay enabled.
    {
        const auto selection =
            routed_selection({L"1", L"0"}, {L"1", L"1"}, "left RenderLive2D=0 selects the left draw");
        check(selection.left_thunk && !selection.right_thunk, "RenderLive2D=0 gates only its own side");
        check(!selection.left_composite && !selection.right_composite,
              "RenderLive2D=0 keeps the compositing of both enabled routes");
    }
    {
        const auto selection =
            routed_selection({L"1", L"1"}, {L"1", L"0"}, "right RenderLive2D=0 selects the right draw");
        check(!selection.left_thunk && selection.right_thunk, "the right control is independent of the left one");
        check(!selection.left_composite && !selection.right_composite,
              "RenderLive2D=0 keeps the compositing of both enabled routes");
    }
    {
        const auto selection = routed_selection({L"1", L"0"}, {L"1", L"0"}, "both RenderLive2D=0 selects both draws");
        check(selection.left_thunk && selection.right_thunk, "both RenderLive2D=0 gate both draws");
        check(!selection.left_composite && !selection.right_composite, "enabled routes keep their compositing");
    }
    puts("PASS: routed Live2D patch selection (both on, main-only, left-off/right-off, RenderLive2D=0 per side, no "
         "unverified site)");
}
// A corrupted site must abort the whole transaction before anything is written.
static void routed_live2d_conflicts() {
    const std::wstring path = routed_ini({L"0", nullptr}, {L"1", L"0"});
    check(gd::routing::load(path.c_str()), "conflict configuration loads");
    DeleteFileW(path.c_str());
    const auto patches = gd::routed_render_patches();
    check(patches.size() == 15,
          "both gated sides with one route off select 11 guards, 2 callbacks and 2 compositor copies");
    for (const auto& patch : patches) {
        auto* site = static_cast<uint8_t*>(gd::at(patch.address));
        const uint8_t original = *site;
        *site ^= 1;
        bool rejected = false;
        try {
            gd::install_timing_and_present();
        } catch (const std::runtime_error&) {
            rejected = true;
        }
        *site = original;
        check(rejected, "conflicting routed render site is rejected before any mutation");
        check(*static_cast<uint8_t*>(gd::at(gd::target::get().present.address)) ==
                  gd::target::get().present.signature.storage[0],
              "routed conflict leaves Present unhooked");
        for (const auto& candidate : patches)
            check(memcmp(gd::at(candidate.address), candidate.before.data(), candidate.before.size()) == 0,
                  "routed conflict leaves every render site unchanged");
    }
    puts("PASS: every routed Live2D site rejects a conflicting byte before any patch or hook");
}
static void expect_site(uintptr_t address, const std::vector<uint8_t>& bytes, const char* what) {
    check(memcmp(gd::at(address), bytes.data(), bytes.size()) == 0, what);
}
static int verify_game_profile(const wchar_t* path) {
    // Map a real loader image without executing game code or loading game dependencies.
    HMODULE image = LoadLibraryExW(path, nullptr, DONT_RESOLVE_DLL_REFERENCES);
    check(image != nullptr, "map DLL for build identification");
    gd::game = image;
    check(gd::validate_game(image), "loaded image matches a supported game build");
    const auto& profile = gd::target::get();
    const auto base = reinterpret_cast<uint8_t*>(image);
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    const auto first_section = IMAGE_FIRST_SECTION(nt);
    const auto check_identity_field = [&](void* field) {
        auto byte = static_cast<uint8_t*>(field);
        const uint8_t original = *byte, other = original ^ 1;
        check(gd::write_memory(byte, &other, 1), "change private mapped metadata");
        check(!gd::validate_game(image) && !gd::target::selected, "modified build identity clears profile");
        check(gd::write_memory(byte, &original, 1), "restore mapped metadata");
    };
    check_identity_field(&nt->OptionalHeader.AddressOfEntryPoint);
    check_identity_field(&first_section->VirtualAddress);
    check_identity_field(base + profile.build.codeview_rva + 4);
    auto* exports = reinterpret_cast<IMAGE_EXPORT_DIRECTORY*>(
        base + nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].VirtualAddress);
    auto* functions = reinterpret_cast<DWORD*>(base + exports->AddressOfFunctions);
    auto avs_main = std::find(functions, functions + exports->NumberOfFunctions, profile.build.avs_main);
    check(avs_main != functions + exports->NumberOfFunctions, "locate AVS main export");
    check_identity_field(avs_main);
    check(gd::validate_game(image), "restored active build");

    const auto ini = routed_ini({L"1", L"1"}, {L"0", nullptr});
    check(gd::routing::load(ini.c_str()), "load compatibility test routing");
    DeleteFileW(ini.c_str());
    check(!gd::routing::hook_requests().empty(), "active routing sites pass before testing a conflict");
    auto* acquire = static_cast<uint8_t*>(gd::at(profile.routing.acquire.address));
    const uint8_t conflict = *acquire ^ 1;
    check(gd::write_memory(acquire, &conflict, 1), "simulate an overlapping runtime patch");
    check(gd::validate_game(image), "runtime patch preserves the recognized build identity");
    bool rejected = false;
    try {
        (void)gd::routing::hook_requests();
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    check(rejected && *acquire == conflict, "routing rejects the overlapping patch and leaves its bytes intact");
    check(memcmp(gd::at(profile.present.address), profile.present.signature.storage.data(),
                 profile.present.signature.length) == 0,
          "failed routing preflight leaves presentation unmodified");
    gd::target::selected = nullptr;
    gd::game = nullptr;
    FreeLibrary(image);
    puts("PASS: loaded build identity, modified metadata rejection and runtime patch conflict");
    return 0;
}
static int verify_routed_image(const wchar_t* path, const wchar_t* mode) {
    const auto image_hash = gd::sha256_file(path);
    check(gd::target::select(image_hash), "supported game file selects one central address profile");
    std::ifstream file(path, std::ios::binary);
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    check(bytes.size() >= 4096, "PE file size");
    auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(bytes.data());
    auto nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(bytes.data() + dos->e_lfanew);
    auto image =
        static_cast<uint8_t*>(VirtualAlloc(nullptr, nt->OptionalHeader.SizeOfImage, MEM_RESERVE, PAGE_NOACCESS));
    check(image != nullptr, "reserve isolated PE image");
    check(VirtualAlloc(image, nt->OptionalHeader.SizeOfHeaders, MEM_COMMIT, PAGE_READWRITE) != nullptr,
          "commit headers");
    memcpy(image, bytes.data(), nt->OptionalHeader.SizeOfHeaders);
    auto section = IMAGE_FIRST_SECTION(nt);
    for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++section) {
        if (!section->SizeOfRawData)
            continue;
        check(VirtualAlloc(image + section->VirtualAddress, section->SizeOfRawData, MEM_COMMIT,
                           PAGE_EXECUTE_READWRITE) != nullptr,
              "commit file section");
        memcpy(image + section->VirtualAddress, bytes.data() + section->PointerToRawData, section->SizeOfRawData);
    }
    gd::game = reinterpret_cast<HMODULE>(image);
    gd::config.refresh = 120;
    gd::config.animation_timing = 2;
    gd::config.note_smoothing = 1;
    gd::config.diagnostics = false;
    // The legacy [display] switches stay legacy-mode only: routed mode must
    // ignore them completely, so keep them enabled for the whole run.
    gd::config.disable_live2d = true;
    gd::config.disable_side_compositing = true;
    routed_live2d_matrix();
    routed_live2d_conflicts();
    struct Case {
        const wchar_t* name;
        RouteSpec left, right;
        bool left_gate, right_gate, left_route, right_route;
        bool force_result = false;
    } cases[]{
        {L"left-off", {L"0", nullptr}, {L"1", L"1"}, true, false, false, true},
        {L"right-off", {L"1", L"1"}, {L"0", nullptr}, false, true, true, false},
        {L"left-render0", {L"1", L"0"}, {L"1", L"1"}, true, false, true, true},
        {L"right-render0", {L"1", L"1"}, {L"1", L"0"}, false, true, true, true},
        {L"both-on", {L"1", L"1"}, {L"1", nullptr}, false, false, true, true},
        {L"both-off", {L"0", nullptr}, {L"0", nullptr}, true, true, false, false},
        {L"results", {L"0", nullptr}, {L"0", nullptr}, false, true, false, false, true},
    };
    const Case* selected = nullptr;
    for (const auto& candidate : cases)
        if (wcscmp(mode, candidate.name) == 0)
            selected = &candidate;
    check(selected != nullptr, "routed verification mode is left-off, right-off, left-render0, right-render0, both-on "
                               "both-off or results");
    const std::wstring ini = routed_ini(selected->left, selected->right);
    if (selected->force_result)
        check(WritePrivateProfileStringW(L"outputs", L"ForceResultLive2D", L"1", ini.c_str()) != FALSE,
              "write results override");
    check(gd::routing::load(ini.c_str()), "verification configuration loads");
    DeleteFileW(ini.c_str());
    gd::install_timing_and_present();
    const auto& profile = gd::target::get();
    const auto expected = [](const gd::target::Patch& site, bool active) {
        return active ? site.after.copy() : site.before.copy();
    };
    expect_site(profile.live2d_group_left.address, expected(profile.live2d_group_left, selected->left_gate),
                "left screen Live2D callback follows the left policy");
    expect_site(profile.live2d_group_right.address, expected(profile.live2d_group_right, selected->right_gate),
                "right screen Live2D callback follows the right policy independently");
    expect_site(profile.side_copy_left.address, expected(profile.side_copy_left, !selected->left_route),
                "left compositing follows the configured left route");
    expect_site(profile.composite_left.address, expected(profile.composite_left, !selected->left_route),
                "left blit follows the configured left route");
    expect_site(profile.side_copy_right.address, expected(profile.side_copy_right, !selected->right_route),
                "right compositing follows the configured right route");
    expect_site(profile.composite_right.address, expected(profile.composite_right, !selected->right_route),
                "right blit follows the configured right route");
    // Creation is never masked in routed mode and the mapping guards never change.
    for (const auto* site : {&profile.live2d_menu, &profile.live2d_alternate, &profile.live2d_inline})
        expect_site(site->address, site->before.copy(), "routed mode never zeroes the character creation inputs");
    for (const auto* site :
         {&profile.live2d_screen_table_lo, &profile.live2d_screen_table_hi, &profile.live2d_group_placement1,
          &profile.live2d_group_placement2, &profile.live2d_group_placement3, &profile.live2d_group_placement5})
        expect_site(site->address, site->before.copy(), "the proven mapping constants stay untouched");
    // Main (group 0), touch (group 3) and the two compose canvases (4/5) keep their draw callbacks.
    for (const auto* site : {&profile.live2d_group_main, &profile.live2d_group_touch, &profile.live2d_group_canvas_a,
                             &profile.live2d_group_canvas_b, &profile.live2d_group_generic})
        expect_site(site->address, site->before.copy(),
                    "main, touch, canvas and generic Live2D callbacks are forwarded");
    printf("PASS: routed per-side Live2D draw gate on the supported image (%ls): left %s, right %s, left route %s, "
           "right route %s; creation, mapping guards and main/touch/canvas callbacks unchanged; legacy "
           "DisableLive2D/DisableSideCompositing ignored in routed mode\n",
           mode, selected->left_gate ? "gated" : "drawn", selected->right_gate ? "gated" : "drawn",
           selected->left_route ? "on" : "off", selected->right_route ? "on" : "off");
    return 0;
}
static int verify_image(const wchar_t* path, bool disable_live2d, unsigned fps, unsigned animations,
                        bool disable_side_compositing, bool note_smoothing, bool guitar_two_player,
                        gd::AutoplayMode autoplay, bool hand_sync) {
    const auto image_hash = gd::sha256_file(path);
    check(gd::target::select(image_hash), "supported game file selects one central address profile");
    std::ifstream file(path, std::ios::binary);
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    check(bytes.size() >= 4096, "PE file size");
    auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(bytes.data());
    auto nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(bytes.data() + dos->e_lfanew);
    // Reserve the large BSS without committing it. Only file-backed sections
    // are needed for instruction validation and trampoline creation.
    auto image =
        static_cast<uint8_t*>(VirtualAlloc(nullptr, nt->OptionalHeader.SizeOfImage, MEM_RESERVE, PAGE_NOACCESS));
    check(image != nullptr, "reserve isolated PE image");
    check(VirtualAlloc(image, nt->OptionalHeader.SizeOfHeaders, MEM_COMMIT, PAGE_READWRITE) != nullptr,
          "commit headers");
    memcpy(image, bytes.data(), nt->OptionalHeader.SizeOfHeaders);
    auto section = IMAGE_FIRST_SECTION(nt);
    for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++section) {
        if (!section->SizeOfRawData)
            continue;
        check(VirtualAlloc(image + section->VirtualAddress, section->SizeOfRawData, MEM_COMMIT,
                           PAGE_EXECUTE_READWRITE) != nullptr,
              "commit file section");
        memcpy(image + section->VirtualAddress, bytes.data() + section->PointerToRawData, section->SizeOfRawData);
    }
    gd::game = reinterpret_cast<HMODULE>(image);
    check(fps >= 60, "supported verification FPS");
    gd::config.refresh = fps;
    gd::config.diagnostics = true;
    gd::config.disable_live2d = disable_live2d;
    gd::config.disable_side_compositing = disable_side_compositing;
    gd::config.animation_timing = animations;
    gd::config.note_smoothing = note_smoothing;
    gd::config.guitar_two_player = true;
    std::vector<gd::InlineHook> guitar_hooks;
    gd::guitar::configure(guitar_hooks);
    gd::config.guitar_two_player = guitar_two_player;
    const auto& autoplay_sites = gd::target::get().autoplay_patches;
    const bool automatic = autoplay != gd::AutoplayMode::Off;
    gd::config.autoplay = autoplay == gd::AutoplayMode::BuiltIn;
    gd::config.hand_sync_ms = hand_sync ? 100 : 0;
    if (autoplay == gd::AutoplayMode::External) {
        // Simulate Spice applying the full patch before loading Arena Fix.
        for (const auto& site : autoplay_sites) {
            check(!memcmp(gd::at(site.address), site.before.storage.data(), site.before.length),
                  "stock AUTOPLAY site matches the selected game build");
            memcpy(gd::at(site.address), site.after.storage.data(), site.after.length);
        }
    }
    check(gd::detect_autoplay(gd::config.autoplay) == autoplay, "selected AUTOPLAY mode");
    if (hand_sync && !automatic)
        verify_hand_sync_guards();
    const auto& entry = gd::target::get().entry_single_store;
    const auto* store = static_cast<const uint8_t*>(gd::at(entry.address));
    int32_t displacement;
    memcpy(&displacement, store + 2, sizeof(displacement));
    check(store + 6 + displacement == gd::at(gd::target::get().entry_single_flag),
          "native Guitar entry writes the profiled single-player flag");
    for (auto return_va : gd::target::get().note_position_returns) {
        auto instruction = static_cast<const uint8_t*>(gd::at(return_va)) - 5;
        int32_t relative;
        memcpy(&relative, instruction + 1, sizeof(relative));
        check(*instruction == 0xe8 && instruction + 5 + relative == gd::at(gd::target::get().note_position.address),
              "GF visual-only caller allowlist resolves to native note projection calls");
    }
    for (const auto& read : gd::target::get().dm_clock_reads) {
        const auto* instruction = static_cast<const uint8_t*>(gd::at(read.site.address));
        check(read.site.signature.length == 8 && memcmp(instruction, read.site.signature.storage.data(), 8) == 0,
              "DM note clock VEX instruction matches the selected profile bytes");
        check(instruction[0] == 0xc5 && (instruction[1] == 0xfa || instruction[1] == 0x7a) && instruction[2] == 0x10 &&
                  (instruction[3] & 0xc7) == 0x05,
              "DM note clock site is a RIP-relative VEX MOVSS load");
        int32_t relative = 0;
        memcpy(&relative, instruction + 4, sizeof(relative));
        const auto destination = ((instruction[1] & 0x80) ? 0U : 8U) | ((instruction[3] >> 3) & 7U);
        check(instruction + 8 + relative == gd::at(gd::target::get().dm_clock_raw) && destination == read.destination,
              "DM note clock site reads its declared shared raw global into the selected XMM register");
    }
    const bool suppress_characters = disable_live2d || disable_side_compositing;
    for (const auto& hook : gd::selection_diagnostic_hooks()) {
        auto site = static_cast<uint8_t*>(gd::at(hook.address));
        *site ^= 1;
        bool rejected = false;
        try {
            gd::install_timing_and_present();
        } catch (const std::runtime_error&) {
            rejected = true;
        }
        *site ^= 1;
        check(rejected && *static_cast<uint8_t*>(gd::at(gd::target::get().present.address)) ==
                              gd::target::get().present.signature.storage[0],
              "selection diagnostic conflict rejected before any patches");
    }
    const auto animation_hooks = gd::animation_hooks();
    if (fps > 60 && animations) {
        for (const auto& hook : animation_hooks) {
            auto site = static_cast<uint8_t*>(gd::at(hook.address));
            *site ^= 1;
            bool rejected = false;
            try {
                gd::install_timing_and_present();
            } catch (const std::runtime_error&) {
                rejected = true;
            }
            *site ^= 1;
            check(rejected, "conflicting animation hook rejected");
            check(*static_cast<uint8_t*>(gd::at(gd::target::get().present.address)) ==
                      gd::target::get().present.signature.storage[0],
                  "animation conflict leaves Present unhooked");
        }
    }
    if (fps > 60) {
        auto timed_hooks = gd::timer_hooks();
        const auto scene_hooks = gd::scene_timing_hooks();
        timed_hooks.insert(timed_hooks.end(), scene_hooks.begin(), scene_hooks.end());
        for (const auto& hook : timed_hooks) {
            auto site = static_cast<uint8_t*>(gd::at(hook.address));
            *site ^= 1;
            bool rejected = false;
            try {
                gd::install_timing_and_present();
            } catch (const std::runtime_error&) {
                rejected = true;
            }
            *site ^= 1;
            check(rejected && *static_cast<uint8_t*>(gd::at(gd::target::get().present.address)) ==
                                  gd::target::get().present.signature.storage[0],
                  "timer conflict rejected before any hooks");
        }
        std::vector<uintptr_t> patch_sites{gd::target::get().cursor_call.address,
                                           gd::target::get().play_decrement.address};
        for (const auto* patch : gd::scene_timing_patches())
            patch_sites.push_back(patch->address);
        for (const auto& hook : gd::scene_inline_hooks(automatic))
            patch_sites.push_back(hook.site->address);
        if (automatic)
            for (const auto& site : autoplay_sites)
                patch_sites.push_back(site.address);
        if (guitar_two_player) {
            patch_sites.push_back(gd::target::get().guitar_song_menu.address);
            for (const auto& hook : guitar_hooks)
                patch_sites.push_back(hook.site->address);
        }
        const auto dm_note_hooks = gd::note_inline_hooks();
        check(dm_note_hooks.size() == 5, "Diagnostics includes all DM note clock sites in timing transactions");
        for (const auto& hook : dm_note_hooks)
            patch_sites.push_back(hook.site->address);
        if (animations)
            for (const auto& hook : gd::animation_inline_hooks())
                patch_sites.push_back(hook.site->address);
        for (uintptr_t va : patch_sites) {
            auto site = static_cast<uint8_t*>(gd::at(va));
            *site ^= 1;
            bool rejected = false;
            try {
                gd::install_timing_and_present();
            } catch (const std::runtime_error&) {
                rejected = true;
            }
            *site ^= 1;
            check(rejected && *static_cast<uint8_t*>(gd::at(gd::target::get().present.address)) ==
                                  gd::target::get().present.signature.storage[0],
                  "timing patch conflict rejected before any hooks");
        }
    }
    const auto characters = gd::live2d_patches();
    if (suppress_characters) {
        // Each conflicting site must abort before any hook or patch is applied.
        for (const auto& patch : characters) {
            auto site = static_cast<uint8_t*>(gd::at(patch.address));
            const uint8_t original = *site;
            *site ^= 1;
            bool rejected = false;
            try {
                gd::install_timing_and_present();
            } catch (const std::runtime_error&) {
                rejected = true;
            }
            check(rejected, "conflicting Live2D patch rejected");
            check(*static_cast<uint8_t*>(gd::at(gd::target::get().present.address)) ==
                      gd::target::get().present.signature.storage[0],
                  "conflict leaves Present unhooked");
            *site = original;
            for (const auto& candidate : characters)
                check(memcmp(gd::at(candidate.address), candidate.before.data(), candidate.before.size()) == 0,
                      "conflict leaves all character patch sites unchanged");
        }
    }
    routing_seam_fixture();
    routing_transaction_fixture();
    verify_entry_count(false);
    verify_guitar_lanes(false);
    gd::install_timing_and_present();
    verify_hand_sync_hooks(hand_sync && !automatic);
    for (size_t i = 0; i < autoplay_sites.size(); ++i) {
        const auto& site = autoplay_sites[i];
        const auto& expected = automatic ? site.after : site.before;
        const auto* actual = static_cast<const uint8_t*>(gd::at(site.address));
        if (i == gd::target::autoplay_feedback_index && fps > 60) {
            if (automatic)
                check(actual[0] == 0xe9 && !memcmp(actual + 5, expected.storage.data() + 5, expected.length - 5),
                      "elapsed AUTOPLAY feedback keeps the native tail");
            else
                check(*static_cast<uint8_t*>(gd::at(gd::target::get().judgment_feedback_step.address)) == 0xe9,
                      "manual play retains the original elapsed feedback hook");
        } else
            check(!memcmp(actual, expected.storage.data(), expected.length), "AUTOPLAY patch matches selected mode");
    }
    printf("PASS: AUTOPLAY %s at %u Hz\n", automatic ? (gd::config.autoplay ? "built-in" : "external") : "off", fps);
    const auto verify_guitar_site = [&](const gd::target::Site& site) {
        const bool unchanged = memcmp(gd::at(site.address), site.signature.storage.data(), site.signature.length) == 0;
        check(unchanged != guitar_two_player, "Guitar 2P switch controls each hook site");
    };
    verify_guitar_site(gd::target::get().guitar_song_menu);
    for (const auto& hook : guitar_hooks)
        verify_guitar_site(*hook.site);
    verify_entry_count(guitar_two_player);
    verify_guitar_lanes(guitar_two_player);
    puts(guitar_two_player ? "PASS: Guitar 2P enabled, all hook sites installed"
                           : "PASS: Guitar 2P disabled, all hook sites unchanged");
    selection_diagnostics_test();
    native_selection_motion_test();
    native_selection_motion_test(true);
    for (const auto& hook : animation_hooks)
        check(*static_cast<uint8_t*>(gd::at(hook.address)) == (fps > 60 && animations ? 0xe9 : hook.signature[0]),
              "animation switch controls all detours");
    if (fps > 60 && animations) {
        native_animation_test(animations);
        native_sprite_test();
    }
    for (const auto& patch : characters) {
        const auto& expected = (disable_live2d || disable_side_compositing) ? patch.after : patch.before;
        check(memcmp(gd::at(patch.address), expected.data(), expected.size()) == 0,
              "selected Live2D or side-compositing switch controls each guarded patch");
    }
    const auto& profile = gd::target::get();
    for (const auto* patch : {&profile.side_copy_left, &profile.side_copy_right, &profile.side_composite_copy}) {
        const auto& expected = disable_side_compositing ? patch->after : patch->before;
        check(memcmp(gd::at(patch->address), expected.storage.data(), expected.length) == 0,
              "side-compositing option controls each guarded copy site");
    }
    // Exercise the real two pair builders on their empty-vector paths. No
    // dependency imports, model loaders or renderer are called on these paths.
    // Nonzero IDs with the switch enabled must take the same branches as zero
    // IDs with the switch disabled, including the existing menu cleanup.
    auto menu_vector = static_cast<uint64_t*>(gd::at(gd::target::get().menu_character_vector));
    check(VirtualAlloc(menu_vector, 24, MEM_COMMIT, PAGE_READWRITE) != nullptr, "commit isolated empty menu vector");
    auto selections = static_cast<uint32_t*>(gd::at(gd::target::get().saved_characters));
    check(VirtualAlloc(selections, 8, MEM_COMMIT, PAGE_READWRITE) != nullptr, "commit isolated saved selections");
    selections[0] = 2;
    selections[1] = 3;
    const unsigned id = suppress_characters ? 3 : 0;
    using PairBuilder = void(__fastcall*)(unsigned, unsigned);
    reinterpret_cast<PairBuilder>(gd::at(gd::target::get().menu_character_builder))(id, id);
    reinterpret_cast<PairBuilder>(gd::at(gd::target::get().alternate_character_builder))(id, id);
    check(menu_vector[0] == 0 && menu_vector[1] == 0 && menu_vector[2] == 0,
          "disabled menu creates no character controllers");
    check(selections[0] == 2 && selections[1] == 3, "saved character selections retained");
    if (suppress_characters) {
        // Run the patched inlined gameplay instruction block in a tiny harness
        // with nonzero EBX/EDI, preserving the caller's nonvolatile registers.
        std::vector<uint8_t> code{0x53, 0x57, 0xbb, 0x02, 0, 0, 0, 0xbf, 0x03, 0, 0, 0};
        auto block = static_cast<uint8_t*>(gd::at(gd::target::get().live2d_inline.address));
        code.insert(code.end(), block, block + gd::target::get().live2d_inline.after.length);
        const uint8_t tail[]{0x48, 0x89, 0xf8, 0x48, 0xc1, 0xe0, 0x20, 0x48, 0x09, 0xd8, 0x5f, 0x5b, 0xc3};
        code.insert(code.end(), std::begin(tail), std::end(tail));
        void* stub = VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        check(stub != nullptr, "allocate character ID instruction harness");
        memcpy(stub, code.data(), code.size());
        DWORD old;
        check(VirtualProtect(stub, 4096, PAGE_EXECUTE_READ, &old) != FALSE, "protect instruction harness");
        FlushInstructionCache(GetCurrentProcess(), stub, code.size());
        check(reinterpret_cast<uint64_t (*)()>(stub)() == 0, "gameplay block masks both character IDs");
        VirtualFree(stub, 0, MEM_RELEASE);
    }
    printf("PASS: DisableLive2D=%d DisableSideCompositing=%d at %u FPS; native empty-character branches, saved "
           "selections, %zu guarded patch sites\n",
           disable_live2d, disable_side_compositing, fps, characters.size());
    if (fps > 60) {
        for (const auto* patch : {&gd::target::get().frame_wait, &gd::target::get().play_decrement})
            check(memcmp(gd::at(patch->address), patch->after.storage.data(), patch->after.length) == 0,
                  "timing instruction replacements match selected profile");
        for (const auto* site : {&gd::target::get().filter_division0, &gd::target::get().filter_division1})
            check(memcmp(gd::at(site->address), site->signature.storage.data(), site->signature.length) == 0,
                  "native filter divisions retained; output is audio anchored");
        native_timer_test();
        native_entry_timer_test();
        native_song_clock_test();
        native_scene_timing_test();
    } else {
        const auto& patch = gd::target::get().frame_wait;
        check(memcmp(gd::at(patch.address), patch.before.storage.data(), patch.before.length) == 0,
              "60 FPS retains original wait");
    }
    check(*static_cast<float*>(gd::at(gd::target::get().constant_60)) == 60.0f, "shared 60 constant unchanged");
    check(*static_cast<float*>(gd::at(gd::target::get().constant_afp)) == 0.01667666807770729f,
          "shared AFP step unchanged");
    for (uintptr_t va : {gd::target::get().present.address, gd::target::get().note_batch.address,
                         gd::target::get().note_position.address, gd::target::get().note_draw.address})
        check(*static_cast<uint8_t*>(gd::at(va)) == 0xe9, "function detour installed");
    for (const auto* site : {&gd::target::get().frame, &gd::target::get().audio, &gd::target::get().song_filter})
        check(*static_cast<uint8_t*>(gd::at(site->address)) == (fps > 60 ? 0xe9 : site->signature.storage[0]),
              "timing detours follow FPS setting");
    routing_record_fixture();
    routing_bootstrap_fixture();
    routing_hook_request_fixture();
    routing_source_contract_fixture();
    routing_auxiliary_chain_fixture();
    MH_Uninitialize();
    VirtualFree(image, 0, MEM_RELEASE);
    check(gd::sha256_file(path) == image_hash, "original file unchanged");
    puts("PASS: instruction guards, MinHook trampolines, selected timing mode and note diagnostics");
    puts("PASS: shared constants and original game file unchanged; no game dependencies loaded");
    return 0;
}
static void dump_timing_sites() {
    gd::target::select(gd::target::supported[0]->sha256);
    gd::config.refresh = 240;
    gd::config.animation_timing = 2;
    const auto& p = gd::target::get();
    bool first = true;
    printf("{\"sha256\":\"%s\",\"sites\":[", p.sha256.data());
    auto emit = [&](uintptr_t address, size_t size, const char* kind) {
        printf("%s{\"address\":\"0x%llx\",\"size\":%zu,\"kind\":\"%s\"}", first ? "" : ",",
               static_cast<unsigned long long>(address), size, kind);
        first = false;
    };
    for (const auto& h : gd::scene_inline_hooks())
        emit(h.site->address, h.site->signature.length, "inline");
    for (const auto& h : gd::animation_inline_hooks())
        emit(h.site->address, h.site->signature.length, "inline");
    for (const auto& group : {gd::timer_hooks(), gd::scene_timing_hooks(), gd::animation_hooks()})
        for (const auto& h : group)
            emit(h.address, h.signature.size(), "function");
    for (const auto* s : {&p.present, &p.frame, &p.audio, &p.song_filter})
        emit(s->address, s->signature.length, "function");
    for (const auto* s : gd::scene_timing_patches())
        emit(s->address, s->before.length, "byte");
    for (const auto* s : {&p.frame_wait, &p.play_decrement})
        emit(s->address, s->before.length, "byte");
    emit(p.cursor_call.address, p.cursor_call.signature.length, "call");
    emit(p.afp_import, sizeof(void*), "import");
    puts("]}");
}
int wmain(int argc, wchar_t** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    setvbuf(stderr, nullptr, _IONBF, 0);
    SetUnhandledExceptionFilter([](EXCEPTION_POINTERS* e) -> LONG {
        HMODULE module = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(e->ExceptionRecord->ExceptionAddress), &module);
        wchar_t path[MAX_PATH]{};
        GetModuleFileNameW(module, path, MAX_PATH);
        fprintf(stderr, "Native exception %08lx at %p (module %ls + %llx)\n", e->ExceptionRecord->ExceptionCode,
                e->ExceptionRecord->ExceptionAddress, path,
                uintptr_t(e->ExceptionRecord->ExceptionAddress) - uintptr_t(module));
        fprintf(stderr, "Access=%llu address=%llx RCX=%llx RDX=%llx R8=%llx R9=%llx R10=%llx R11=%llx\n",
                e->ExceptionRecord->ExceptionInformation[0], e->ExceptionRecord->ExceptionInformation[1],
                e->ContextRecord->Rcx, e->ContextRecord->Rdx, e->ContextRecord->R8, e->ContextRecord->R9,
                e->ContextRecord->R10, e->ContextRecord->R11);
        return EXCEPTION_EXECUTE_HANDLER;
    });
    try {
        gd::self = GetModuleHandleW(nullptr);
        if (argc == 2 && wcscmp(argv[1], L"--test-note-clock") == 0) {
            note_clock_test();
            return 0;
        }
        if (argc == 2 && wcscmp(argv[1], L"--test-note-config") == 0) {
            note_config_test();
            return 0;
        }
        if (argc == 2 && wcscmp(argv[1], L"--test-output-resolutions") == 0) {
            output_resolution_config_test();
            return 0;
        }
        if (argc == 2 && wcscmp(argv[1], L"--test-note-rendering") == 0) {
            note_rendering_test();
            return 0;
        }
        if (argc == 2 && wcscmp(argv[1], L"--test-dm-note-rendering") == 0) {
            dm_note_rendering_test();
            return 0;
        }
        if (argc == 2 && wcscmp(argv[1], L"--test-method-lookup") == 0) {
            method_lookup_test::test();
            puts("PASS: COM original-method lookup across misses, hooked vtables, indices and registry growth");
            return 0;
        }
        if (argc == 2 && wcscmp(argv[1], L"--benchmark-method-lookup") == 0) {
            method_lookup_test::benchmark();
            return 0;
        }
        if (argc == 2 && wcscmp(argv[1], L"--dump-timing-sites") == 0) {
            dump_timing_sites();
            return 0;
        }
        if (argc == 2 && wcscmp(argv[1], L"--test-timing") == 0) {
            timing_math_test();
            return 0;
        }
        if (argc == 2 && wcscmp(argv[1], L"--test-hand-sync") == 0) {
            hand_sync_test();
            return 0;
        }
        if (argc == 2 && wcscmp(argv[1], L"--test-inline-hook") == 0) {
            inline_hook_test();
            guitar_two_player_test();
            return 0;
        }
        if (argc == 2 && wcscmp(argv[1], L"--test-animation-clock") == 0) {
            animation_clock_test();
            return 0;
        }
        if ((argc >= 3 && argc <= 5) && wcscmp(argv[1], L"--check-config") == 0) {
            wchar_t path[MAX_PATH];
            GetModuleFileNameW(nullptr, path, MAX_PATH);
            if (auto slash = wcsrchr(path, L'\\'))
                slash[1] = 0;
            wcscat_s(path, L"gd-arena-fix.ini");
            auto selected = gd::read_config(path);
            const auto expected = wcstoul(argv[2], nullptr, 10);
            printf("Config: %ux%u @ %u Hz; DisableLive2D=%d; DisableSideCompositing=%d\n", selected.width,
                   selected.height, selected.refresh, selected.disable_live2d, selected.disable_side_compositing);
            check(selected.refresh == expected && gd::valid_config(selected),
                  "requested mode reaches native config reader");
            if (argc >= 4)
                check(selected.disable_live2d == (wcstoul(argv[3], nullptr, 10) != 0),
                      "INI Live2D preference reaches native reader");
            if (argc >= 5)
                check(selected.disable_side_compositing == (wcstoul(argv[4], nullptr, 10) != 0),
                      "side-compositing preference reaches native config reader");
            puts("PASS: native INI configuration");
            return 0;
        }
        if (argc == 3 && wcscmp(argv[1], L"--verify-game-profile") == 0)
            return verify_game_profile(argv[2]);
        if (argc >= 4 && wcscmp(argv[1], L"--verify-image-routed") == 0)
            return verify_routed_image(argv[2], argv[3]);
        if (argc >= 3 && wcscmp(argv[1], L"--verify-image") == 0)
            return verify_image(
                argv[2], argc >= 4 && wcstoul(argv[3], nullptr, 10) != 0,
                argc >= 5 ? wcstoul(argv[4], nullptr, 10) : 120, argc >= 6 ? wcstoul(argv[5], nullptr, 10) : 2,
                argc >= 7 && wcstoul(argv[6], nullptr, 10) != 0, argc >= 8 && wcstoul(argv[7], nullptr, 10) != 0,
                argc < 9 || wcstoul(argv[8], nullptr, 10) != 0,
                argc >= 10 ? static_cast<gd::AutoplayMode>(wcstoul(argv[9], nullptr, 10)) : gd::AutoplayMode::Off,
                argc >= 11 && wcstoul(argv[10], nullptr, 10) != 0);
        if (argc >= 2 && wcscmp(argv[1], L"--rendering") == 0) {
            check(argc == 4 || argc == 5, "usage: --rendering WIDTH HEIGHT [discard|copy|flip]");
            output_width = gd::config.width = wcstoul(argv[2], nullptr, 10);
            output_height = gd::config.height = wcstoul(argv[3], nullptr, 10);
            check(gd::valid_config(gd::config), "requested output resolution is supported");
            if (argc == 5) {
                if (wcscmp(argv[4], L"copy") == 0)
                    native_smoke_effect = D3DSWAPEFFECT_COPY;
                else if (wcscmp(argv[4], L"flip") == 0)
                    native_smoke_effect = D3DSWAPEFFECT_FLIP;
                else
                    check(wcscmp(argv[4], L"discard") == 0, "swap effect is discard, copy, or flip");
            }
            printf("Direct3D smoke mode: %ux%u (%s)\n", output_width, output_height,
                   native_smoke_effect == D3DSWAPEFFECT_COPY   ? "copy"
                   : native_smoke_effect == D3DSWAPEFFECT_FLIP ? "flip"
                                                               : "discard");
        } else if (argc == 2 &&
                   (wcscmp(argv[1], L"--native-rendering") == 0 || wcscmp(argv[1], L"--native-direct") == 0 ||
                    wcscmp(argv[1], L"--native-direct-copy") == 0)) {
            if (wcscmp(argv[1], L"--native-direct") == 0)
                native_smoke_effect = D3DSWAPEFFECT_FLIP;
            else if (wcscmp(argv[1], L"--native-direct-copy") == 0)
                native_smoke_effect = D3DSWAPEFFECT_COPY;
            output_width = gd::config.width;
            output_height = gd::config.height;
        }
        gd::FractionalTicks ticks;
        unsigned total = 0;
        for (int i = 0; i < 1200; ++i)
            total += ticks.advance(1.0 / 120.0);
        check(total == 3000, "fractional 120 Hz fallback preserves 300 units/sec");
        check(std::abs(gd::afp_step(1.0 / 120.0) * 2 - gd::afp_step(1.0 / 60.0)) < 1e-7, "AFP equal elapsed time");
        check(!gd::validate_game(GetModuleHandleW(nullptr)), "unknown binary rejected by build identity");
        puts("PASS: timing arithmetic and unsupported-build rejection");
        fullscreen_window_test();
        IDirect3D9Ex* factory = nullptr;
        hr(Direct3DCreate9Ex(D3D_SDK_VERSION, &factory), "Direct3DCreate9Ex");
        bool supports120 = false;
        D3DDISPLAYMODEFILTER filter{sizeof(filter), D3DFMT_X8R8G8B8, D3DSCANLINEORDERING_UNKNOWN};
        const UINT count = factory->GetAdapterModeCountEx(0, &filter);
        for (UINT i = 0; i < count; ++i) {
            D3DDISPLAYMODEEX mode{};
            mode.Size = sizeof(mode);
            if (SUCCEEDED(factory->EnumAdapterModesEx(0, &filter, i, &mode)) && mode.Width == output_width &&
                mode.Height == output_height && mode.RefreshRate == 120)
                supports120 = true;
        }
        printf("Native adapter 0 enumerates %ux%u@120: %s\n", output_width, output_height, supports120 ? "YES" : "NO");
        gd::wrap_factory(factory);
        HWND window = CreateWindowExW(0, L"STATIC", L"gd-arena-fix hidden smoke test", WS_OVERLAPPEDWINDOW, 0, 0, 640,
                                      480, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        check(window != nullptr, "hidden test window");
        const bool direct_swapchain = native_smoke_effect != D3DSWAPEFFECT_DISCARD;
        const UINT fixture_backbuffer_count = native_smoke_effect == D3DSWAPEFFECT_FLIP ? 2 : 1;
        D3DPRESENT_PARAMETERS pp{};
        pp.BackBufferWidth = 3840;
        pp.BackBufferHeight = 2160;
        pp.BackBufferFormat = D3DFMT_X8R8G8B8;
        pp.BackBufferCount = fixture_backbuffer_count;
        pp.SwapEffect = native_smoke_effect;
        pp.Windowed = TRUE;
        pp.hDeviceWindow = window;
        IDirect3DDevice9Ex* device = nullptr;
        hr(factory->CreateDeviceEx(0, D3DDEVTYPE_HAL, window, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, nullptr,
                                   &device),
           "hooked CreateDeviceEx");
        check_input_extent(window, true);
        background_upload_test(device);
        scaling_test(device);
        if (direct_swapchain)
            direct_backbuffer_present_test(device, native_smoke_effect, fixture_backbuffer_count);
        gd::config.refresh = 120;
        check(SetWindowPos(window, nullptr, 0, 0, 3840, 2160, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) != FALSE,
              "simulate game restoring oversized window before reset");
        hr(device->ResetEx(&pp, nullptr), "hooked ResetEx");
        check_input_extent(window, true);
        scaling_test(device);
        if (direct_swapchain)
            direct_backbuffer_present_test(device, native_smoke_effect, fixture_backbuffer_count);
        puts("PASS: ResetEx recreates the logical canvas and restores physical input dimensions");
        auto physical = gd::physical_backbuffer();
        device->SetRenderTarget(0, physical);
        physical->Release();
        gd::release_canvas();
        device->Release();
        factory->Release();
        DestroyWindow(window);
        puts("ALL SMOKE TESTS PASSED (windowed; game timing and fullscreen remain untested)");
        return 0;
    } catch (const std::exception& e) {
        fprintf(stderr, "FAIL: %s\n", e.what());
        return 1;
    }
}
