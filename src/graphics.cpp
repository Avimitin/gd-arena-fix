#include "mod.h"
#include "backgrounds.h"
#include "characters.h"
#include "frame_profile.h"
#include "guitar_two_player.h"
#include "live2d_fit.h"
#include "navigation.h"
#include "notes.h"
#include "routing.h"
#include "shutters.h"
#include "video_transfer.h"
#include "webp_image.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <intrin.h>
#include <limits>
#include <map>
#include <memory>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mutex>
#include <roapi.h>
#include <thread>
#include <wincodec.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <wrl/client.h>

#define WHEN(c, ...) ((void)((c) && ((__VA_ARGS__), 1)))
#define FN(sig, ...)                                                                                                   \
    sig {                                                                                                              \
        __VA_ARGS__;                                                                                                   \
    }
#define HK(name, sig, ...) constexpr auto name = +[] sig { __VA_ARGS__; }

namespace gd {
namespace {
struct OverlayPointer {
    HWND focus, output;
    RECT content;
    unsigned width, height;
};
thread_local const OverlayPointer* active_overlay_pointer = nullptr;
FN(bool owns_pointer(const OverlayPointer& r), const HWND fg = GetForegroundWindow();
   return fg == r.output || IsChild(r.output, fg))
HK(overlay_foreground, ()->HWND, const auto* r = active_overlay_pointer;
   return r && owns_pointer(*r) ? r->focus : GetForegroundWindow());
HK(overlay_screen_to_client, (HWND w, POINT* pt)->BOOL, const auto* r = active_overlay_pointer;
   if (!pt || !r || w != r->focus || !owns_pointer(*r)) return ScreenToClient(w, pt); RECT src{}, vis{};
   POINT cl = *pt, px{};
   if (!GetClientRect(w, &src) || !GetClientRect(r->output, &vis) || !ScreenToClient(r->output, &cl)) return FALSE;
   WHEN(!routing::map_pointer(vis, r->width, r->height, cl, px) ||
            !routing::map_pointer(r->content, src.right, src.bottom, px, *pt),
        *pt = {-32768, -32768});
   return TRUE);
FN(void prepare_overlay_pointer(void* wrapped_present), HMODULE host = nullptr;
   if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(wrapped_present), &host) ||
       host != GetModuleHandleW(nullptr)) return;
   void** fg = import_slot(host, "GetForegroundWindow"), ** coord = import_slot(host, "ScreenToClient");
   if (!fg || !coord ||
       (*fg == reinterpret_cast<void*>(overlay_foreground) &&
        *coord == reinterpret_cast<void*>(overlay_screen_to_client)) ||
       *fg != reinterpret_cast<void*>(GetForegroundWindow) || *coord != reinterpret_cast<void*>(ScreenToClient)) return;
   void* conv = reinterpret_cast<void*>(overlay_screen_to_client), *foc = reinterpret_cast<void*>(overlay_foreground);
   WHEN(!write_memory(coord, &conv, sizeof(conv)) ||
            (!write_memory(fg, &foc, sizeof(foc)) &&
             (conv = reinterpret_cast<void*>(ScreenToClient), write_memory(coord, &conv, sizeof(conv)), true)),
        log("WARNING: Spice overlay mouse mapping could not be initialized")))
} // namespace

static IDirect3DDevice9Ex* device = nullptr;
FN(IDirect3DDevice9* characters::device(), return gd::device)
static IDirect3DSurface9* canvas = nullptr;
static bool canvas_bound = false, movie_canvas_bound = false, canvas_is_backbuffer = false;
static IDirect3DSurface9* const* movie_canvas_slot = nullptr;
static thread_local std::vector<uint8_t> native_up_vertices;
static thread_local std::vector<D3DRECT> native_clear_rects;
static std::atomic_flag warned_unhandled_up = ATOMIC_FLAG_INIT;
static HWND main_window = nullptr;
static HMONITOR main_monitor = nullptr;
static unsigned logical_width = 3840, logical_height = 2160;
static std::vector<IDirect3DSwapChain9*> main_chains;
static thread_local bool internal_call = false;
static Microsoft::WRL::ComPtr<IDirect3DSwapChain9> overlay_chain, native_main_chain;
static thread_local IDirect3DSwapChain9* overlay_pass = nullptr;

template <class Fn, class Obj>
FN(static Fn orig_vfn(Obj* o, size_t slot), return reinterpret_cast<Fn>(original_method(o, slot)))
static HK(routed_chain_present,
          (IDirect3DSwapChain9 * ch, const RECT* s, const RECT* d, HWND w, const RGNDATA* dirty, DWORD fl)->HRESULT,
          return ch == overlay_pass
                     ? D3D_OK
                     : orig_vfn<HRESULT(STDMETHODCALLTYPE*)(IDirect3DSwapChain9*, const RECT*, const RECT*, HWND,
                                                            const RGNDATA*, DWORD)>(ch, 3)(ch, s, d, w, dirty, fl));
FN(static int64_t ratio_round(int64_t v, unsigned num, unsigned den, bool up), const int64_t s = v * num;
   return s / den + (up ? (s % den > 0 ? 1 : 0) : (s % den < 0 ? -1 : 0)))
FN(static void map_viewport(D3DVIEWPORT9& vp, unsigned tw, unsigned th, unsigned fw, unsigned fh),
   const uint64_t r = uint64_t(vp.X) + vp.Width, b = uint64_t(vp.Y) + vp.Height;
   const UINT l = UINT(ratio_round(vp.X, tw, fw, false)), t = UINT(ratio_round(vp.Y, th, fh, false));
   WHEN(tw != fw || th != fh, vp = {l, t, UINT(ratio_round(int64_t(r), tw, fw, true)) - l,
                                    UINT(ratio_round(int64_t(b), th, fh, true)) - t, vp.MinZ, vp.MaxZ}))
FN(static void map_rect(RECT& r, unsigned tw, unsigned th, unsigned fw, unsigned fh),
   WHEN(tw != fw || th != fh,
        r = {LONG(ratio_round(r.left, tw, fw, false)), LONG(ratio_round(r.top, th, fh, false)),
             LONG(ratio_round(r.right, tw, fw, true)), LONG(ratio_round(r.bottom, th, fh, true))}))
struct InternalCall {
    bool prev = internal_call;
    FN(InternalCall(), internal_call = true)
    FN(~InternalCall(), internal_call = prev)
};

FN(void release_canvas(), backgrounds::reset(); characters::reset(); notes::reset(); shutters::reset();
   navigation::reset(); overlay_chain.Reset(); native_main_chain.Reset();
   canvas_bound = movie_canvas_bound = canvas_is_backbuffer = false;
   WHEN(canvas, (canvas->Release(), canvas = nullptr)))
FN(IDirect3DSurface9* physical_backbuffer(), InternalCall bypass; IDirect3DSurface9* surf = nullptr;
   using Fn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9Ex*, UINT, UINT, D3DBACKBUFFER_TYPE, IDirect3DSurface9**);
   WHEN(device, SUCCEEDED(orig_vfn<Fn>(device, 18)(device, 0, 0, D3DBACKBUFFER_TYPE_MONO, &surf))); return surf)
FN(
    static void prepare_routed_overlay(IDirect3DSurface9* phys), Microsoft::WRL::ComPtr<IDirect3DDevice9> nat;
    Microsoft::WRL::ComPtr<IDirect3DSwapChain9> wrapped, real;
    if (!routing::requested() || FAILED(phys->GetDevice(&nat)) || nat.Get() == device ||
        FAILED(device->GetSwapChain(0, &wrapped)) || FAILED(nat->GetSwapChain(0, &real)) ||
        wrapped.Get() == real.Get()) return;
    try {
        hook_method(real.Get(), 10, 3, reinterpret_cast<void*>(routed_chain_present));
    } catch (const std::exception& e) {
        return log("Routed overlay unavailable: %s", e.what());
    } prepare_overlay_pointer((*reinterpret_cast<void***>(wrapped.Get()))[3]);
    overlay_chain = std::move(wrapped); native_main_chain = std::move(real))
FN(
    static bool make_canvas(), InternalCall bypass; if (canvas) return true; auto* phys = physical_backbuffer();
    D3DSURFACE_DESC desc{}; if (!phys || FAILED(phys->GetDesc(&desc))) return WHEN(phys, phys->Release()), false;
    if (desc.Width != config.width || desc.Height != config.height ||
        desc.MultiSampleType != D3DMULTISAMPLE_NONE) return log("ERROR: physical output differs from requested "
                                                                "dimensions, or MSAA is enabled. Check Spice display "
                                                                "overrides."),
    phys->Release(), false;
    D3DPRESENT_PARAMETERS pp{}; IDirect3DSwapChain9* ch = nullptr;
    using GetCh = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9Ex*, UINT, IDirect3DSwapChain9**);
    const bool have_pp = SUCCEEDED(orig_vfn<GetCh>(device, 14)(device, 0, &ch)) && ch &&
                         (SUCCEEDED(ch->GetPresentParameters(&pp)) ? (ch->Release(), true) : (ch->Release(), false));
    const bool ok_fx = have_pp && (pp.SwapEffect == D3DSWAPEFFECT_FLIP || pp.SwapEffect == D3DSWAPEFFECT_COPY);
    const bool match_pp = have_pp && pp.BackBufferWidth == desc.Width && pp.BackBufferHeight == desc.Height &&
                          pp.MultiSampleType == D3DMULTISAMPLE_NONE;
    prepare_routed_overlay(phys); if (!overlay_chain && ok_fx && match_pp) {
        canvas = phys, canvas_is_backbuffer = true;
        log("Native main target reuses physical backbuffer: %ux%u; swap effect=%u, buffers=%u; logical=%ux%u",
            desc.Width, desc.Height, unsigned(pp.SwapEffect), pp.BackBufferCount, logical_width, logical_height);
    } else {
        phys->Release();
        log("Main canvas uses intermediate target: physical=%ux%u; canvas=%ux%u; logical=%ux%u; "
            "presentParameters=%u, swapEffect=%u, buffers=%u, matching=%u",
            desc.Width, desc.Height, desc.Width, desc.Height, logical_width, logical_height, unsigned(have_pp),
            unsigned(pp.SwapEffect), pp.BackBufferCount, unsigned(match_pp));
        const HRESULT hr = device->CreateRenderTarget(desc.Width, desc.Height, desc.Format, D3DMULTISAMPLE_NONE, 0,
                                                      FALSE, &canvas, nullptr);
        if (FAILED(hr))
            return log("ERROR: CreateRenderTarget canvas failed: %08lx", hr), false;
    } if (FAILED(device->SetRenderTarget(0, canvas))) return release_canvas(),
                                  false;
    canvas_bound = true; D3DVIEWPORT9 vp{0, 0, desc.Width, desc.Height, 0.0f, 1.0f};
    const HRESULT hr = device->SetViewport(&vp);
    return SUCCEEDED(hr) ||
           (log("ERROR: setting initial main canvas viewport failed: %08lx", hr), release_canvas(), false))
FN(bool compose(), InternalCall bypass; if (!device || !canvas) return false;
   WHEN(config.keyboard_navigation, navigation::draw(device, canvas)); if (canvas_is_backbuffer) return true;
   auto* phys = physical_backbuffer(); if (!phys) return false;
   const HRESULT hr = device->StretchRect(canvas, nullptr, phys, nullptr, D3DTEXF_NONE); phys->Release();
   static unsigned errors = 0;
   WHEN(FAILED(hr) && errors++ < 8, log("ERROR: main output StretchRect failed: %08lx", hr)); return SUCCEEDED(hr))
FN(IDirect3DSurface9* present_routed_overlay(IDirect3DDevice9Ex* nat, IDirect3DSurface9* main, HWND out, unsigned w,
                                             unsigned h, bool stretch),
   if (!overlay_chain || !nat || !main) return nullptr;
   InternalCall bypass; Microsoft::WRL::ComPtr<IDirect3DSurface9> bb, prev; D3DVIEWPORT9 vp{}; RECT sc{};
   if (FAILED(nat->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) ||
       FAILED(nat->StretchRect(main, nullptr, bb.Get(), nullptr, D3DTEXF_NONE))) return nullptr;
   WHEN(config.keyboard_navigation, navigation::draw(nat, bb.Get()));
   if (FAILED(nat->GetRenderTarget(0, &prev)) || FAILED(nat->GetViewport(&vp)) ||
       FAILED(nat->GetScissorRect(&sc))) return nullptr;
   DWORD scissor_en = FALSE; nat->GetRenderState(D3DRS_SCISSORTESTENABLE, &scissor_en);
   const bool sw = prev.Get() != bb.Get(); if (sw && FAILED(nat->SetRenderTarget(0, bb.Get()))) return nullptr;
   WHEN(scissor_en, nat->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE));
   D3DDEVICE_CREATION_PARAMETERS cp{}; nat->GetCreationParameters(&cp); const OverlayPointer ptr{
       cp.hFocusWindow, out, routing::content_rect(w, h, config.width, config.height, stretch), w, h};
   active_overlay_pointer = &ptr; overlay_pass = native_main_chain.Get();
   overlay_chain->Present(nullptr, nullptr, nullptr, nullptr, D3DPRESENT_DONOTWAIT); active_overlay_pointer = nullptr;
   overlay_pass = nullptr;
   WHEN(scissor_en, nat->SetRenderState(D3DRS_SCISSORTESTENABLE, scissor_en));
   WHEN(sw, (nat->SetRenderTarget(0, prev.Get()), nat->SetViewport(&vp), nat->SetScissorRect(&sc))); return bb.Detach())
FN(
    bool save_surface_bmp(IDirect3DDevice9Ex* owner, IDirect3DSurface9* surf, const wchar_t* path), D3DSURFACE_DESC d{};
    Microsoft::WRL::ComPtr<IDirect3DSurface9> rd; D3DLOCKED_RECT lk{};
    if (!owner || !surf || FAILED(surf->GetDesc(&d)) || (d.Format != D3DFMT_X8R8G8B8 && d.Format != D3DFMT_A8R8G8B8) ||
        FAILED(owner->CreateOffscreenPlainSurface(d.Width, d.Height, d.Format, D3DPOOL_SYSTEMMEM, &rd, nullptr)) ||
        FAILED(owner->GetRenderTargetData(surf, rd.Get())) ||
        FAILED(rd->LockRect(&lk, nullptr, D3DLOCK_READONLY))) return false;
    const DWORD stride = (d.Width * 3 + 3) & ~3u;
    BITMAPFILEHEADER fh{0x4d42, DWORD(sizeof(fh) + sizeof(BITMAPINFOHEADER) + stride * d.Height), 0, 0,
                        DWORD(sizeof(fh) + sizeof(BITMAPINFOHEADER))};
    BITMAPINFOHEADER ih{sizeof(ih), LONG(d.Width), -LONG(d.Height), 1, 24, 0, stride* d.Height}; FILE* f = nullptr;
    uint8_t row[3840 * 3]{}; bool ok = _wfopen_s(&f, path, L"wb") == 0 && stride <= sizeof(row) &&
                                       fwrite(&fh, sizeof(fh), 1, f) == 1 && fwrite(&ih, sizeof(ih), 1, f) == 1;
    for (unsigned y = 0; ok && y < d.Height; ++y) {
        const auto* s = static_cast<const uint8_t*>(lk.pBits) + y * lk.Pitch;
        for (unsigned x = 0; x < d.Width; ++x)
            row[x * 3] = s[x * 4], row[x * 3 + 1] = s[x * 4 + 1], row[x * 3 + 2] = s[x * 4 + 2];
        ok = fwrite(row, stride, 1, f) == 1;
    } WHEN(f && fclose(f) != 0, ok = false);
    rd->UnlockRect(); return ok)
static HK(set_texture, (IDirect3DDevice9Ex * o, DWORD stage, IDirect3DBaseTexture9* tex)->HRESULT,
          return orig_vfn<HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9Ex*, DWORD, IDirect3DBaseTexture9*)>(o, 65)(
              o, stage,
              (o == device && !internal_call && !movie_canvas_bound && !stage && tex)
                  ? notes::substitute(shutters::substitute(backgrounds::substitute(tex)))
                  : tex));
static HK(
    stretch_rect,
    (IDirect3DDevice9Ex * o, IDirect3DSurface9* s, const RECT* sr, IDirect3DSurface9* d, const RECT* dr,
     D3DTEXTUREFILTERTYPE flt)
        ->HRESULT,
    auto orig = orig_vfn<HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9Ex*, IDirect3DSurface9*, const RECT*,
                                                     IDirect3DSurface9*, const RECT*, D3DTEXTUREFILTERTYPE)>(o, 34);
    if (o == device && !internal_call && movie_canvas_slot && s == *movie_canvas_slot && backgrounds::main_region(sr)) {
        profile::Scope span{"Main movie copy"};
        if (auto* surf = backgrounds::replacement_surface(o)) {
            if (SUCCEEDED(orig(o, surf, nullptr, d, dr, flt)))
                return D3D_OK;
            static std::atomic_flag warned{};
            WHEN(!warned.test_and_set(), log("Background: main movie copy failed, keeping original"));
        }
    } return orig(o, s, sr, d, dr, flt));
static HK(
    set_render_target, (IDirect3DDevice9Ex * o, DWORD idx, IDirect3DSurface9* surf)->HRESULT,
    const auto b = profile::start();
    const HRESULT hr = orig_vfn<HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9Ex*, DWORD, IDirect3DSurface9*)>(o,
                                                                                                             37)(o, idx,
                                                                                                                 surf);
    if (b) {
        const auto e = seconds();
        WHEN(e - b >= .0002, profile::record("Slow SetRenderTarget", b, e));
    } WHEN(o == device && idx == 0 && SUCCEEDED(hr),
           (canvas_bound = surf == canvas,
            movie_canvas_bound = surf && movie_canvas_slot && surf == *movie_canvas_slot));
    return hr);
template <class T, size_t Slot, auto Map>
FN(static HRESULT STDMETHODCALLTYPE set_mapped(IDirect3DDevice9Ex* o, const T* v),
   auto orig = orig_vfn<HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9Ex*, const T*)>(o, Slot);
   if (!v || internal_call || o != device || !canvas_bound) return orig(o, v); T adj = *v;
   Map(adj, config.width, config.height, logical_width, logical_height); return orig(o, &adj))
template <class T, size_t Slot, auto Map>
FN(static HRESULT STDMETHODCALLTYPE get_mapped(IDirect3DDevice9Ex* o, T* v),
   const HRESULT hr = orig_vfn<HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9Ex*, T*)>(o, Slot)(o, v);
   WHEN(SUCCEEDED(hr) && v && !internal_call && o == device && canvas_bound,
        Map(*v, logical_width, logical_height, config.width, config.height));
   return hr)
static HK(
    set_scissor_rect, (IDirect3DDevice9Ex * o, const RECT* v)->HRESULT,
    auto orig = orig_vfn<HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9Ex*, const RECT*)>(o, 75);
    if (!v || internal_call || o != device)
        return orig(o, v);
    RECT adj = *v;
    WHEN(canvas_bound, map_rect(adj, config.width, config.height, logical_width, logical_height));
    const HRESULT hr = orig(o, &adj);
    WHEN(SUCCEEDED(hr) && game && config.guitar_two_player && guitar::in_sprite_scissor_set,
         o->SetRenderState(D3DRS_SCISSORTESTENABLE, guitar::want_scissor_test ? TRUE : FALSE));
    return hr);
static HK(
    clear, (IDirect3DDevice9Ex * o, DWORD cnt, const D3DRECT* rects, DWORD fl, DWORD col, float z, DWORD st)->HRESULT,
    auto orig = orig_vfn<HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9Ex*, DWORD, const D3DRECT*, DWORD, DWORD, float,
                                                     DWORD)>(o, 43);
    if (!cnt || !rects || internal_call || o != device || !canvas_bound) return orig(o, cnt, rects, fl, col, z, st);
    D3DRECT stk[16], *adj = stk; if (cnt > std::size(stk)) try {
        native_clear_rects.resize(cnt), adj = native_clear_rects.data();
    } catch (...) { return E_OUTOFMEMORY; } for (DWORD i = 0; i < cnt; ++i) {
        RECT r{rects[i].x1, rects[i].y1, rects[i].x2, rects[i].y2};
        map_rect(r, config.width, config.height, logical_width, logical_height),
            adj[i] = {r.left, r.top, r.right, r.bottom};
    } return orig(o, cnt, adj, fl, col, z, st));
static HK(
    draw_primitive_up,
    (IDirect3DDevice9Ex * o, D3DPRIMITIVETYPE type, UINT prims, const void* verts, UINT stride)->HRESULT,
    auto orig =
        orig_vfn<HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9Ex*, D3DPRIMITIVETYPE, UINT, const void*, UINT)>(o, 83);
    DWORD fvf = 0; if (!verts || !prims || internal_call || o != device || !canvas_bound ||
                       (config.width == logical_width && config.height == logical_height) ||
                       FAILED(orig_vfn<HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9Ex*, DWORD*)>(o, 90)(o, &fvf)) ||
                       (fvf & D3DFVF_POSITION_MASK) != D3DFVF_XYZRHW) return orig(o, type, prims, verts, stride);
    if (stride < 16) return WHEN(
        !warned_unhandled_up.test_and_set(),
        log("WARNING: native main canvas encountered short XYZRHW DrawPrimitiveUP stride %u; those vertices "
            "remain unscaled",
            stride)),
    orig(o, type, prims, verts, stride);
    const uint64_t vc = type == D3DPT_POINTLIST                                      ? prims
                        : type == D3DPT_LINELIST                                     ? uint64_t(prims) * 2
                        : type == D3DPT_LINESTRIP                                    ? uint64_t(prims) + 1
                        : type == D3DPT_TRIANGLELIST                                 ? uint64_t(prims) * 3
                        : (type == D3DPT_TRIANGLESTRIP || type == D3DPT_TRIANGLEFAN) ? uint64_t(prims) + 2
                                                                                     : 0;
    if (!vc) return orig(o, type, prims, verts, stride);
    if (vc > std::numeric_limits<size_t>::max() / stride) return E_OUTOFMEMORY;
    const size_t bytes = size_t(vc) * stride;
    if (native_up_vertices.size() < bytes) try { native_up_vertices.resize(bytes); } catch (...) {
        return WHEN(!warned_unhandled_up.test_and_set(),
                    log("ERROR: native main canvas could not allocate reusable XYZRHW scratch storage")),
               E_OUTOFMEMORY;
    } memcpy(native_up_vertices.data(), verts, bytes);
    const float sx = float(config.width) / float(logical_width), bx = .5f * sx - .5f;
    const float sy = float(config.height) / float(logical_height), by = .5f * sy - .5f;
    for (size_t i = 0, off = 0; i < size_t(vc); ++i, off += stride) {
        float xy[2];
        memcpy(xy, native_up_vertices.data() + off, 8), xy[0] = xy[0] * sx + bx, xy[1] = xy[1] * sy + by;
        memcpy(native_up_vertices.data() + off, xy, 8);
    } return orig(o, type, prims, native_up_vertices.data(), stride));
static HK(set_vertex_shader_constant_f, (IDirect3DDevice9Ex * o, UINT reg, const float* vals, UINT cnt)->HRESULT,
          auto orig = orig_vfn<HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9Ex*, UINT, const float*, UINT)>(o, 94);
          if (!game || !vals || internal_call || o != device || !canvas_bound || reg != 0 || cnt != 4 ||
              reinterpret_cast<uintptr_t>(_ReturnAddress()) !=
                  reinterpret_cast<uintptr_t>(at(target::get().font_projection_constants_return))) return orig(o, reg,
                                                                                                               vals,
                                                                                                               cnt);
          float adj[16]; memcpy(adj, vals, sizeof(adj)); adj[0] = 2.0f / float(logical_width);
          adj[5] = -2.0f / float(logical_height); static std::atomic_flag logged = ATOMIC_FLAG_INIT;
          WHEN(!logged.test_and_set(), log("Native font projection corrected at %p: c0.x %g -> %g, c1.y %g -> %g",
                                           _ReturnAddress(), vals[0], adj[0], vals[5], adj[5]));
          return orig(o, reg, adj, cnt));
FN(void capture_diagnostic_frame(), static bool prev_down = false;
   const bool down = (GetAsyncKeyState(VK_F8) & 0x8000) && (GetAsyncKeyState(VK_CONTROL) & 0x8000) &&
                     (GetAsyncKeyState(VK_SHIFT) & 0x8000);
   const bool pressed = down && !prev_down; prev_down = down; if (!pressed || !device || !canvas) return; DWORD pid = 0;
   GetWindowThreadProcessId(GetForegroundWindow(), &pid); if (pid != GetCurrentProcessId()) return; InternalCall bypass;
   wchar_t dir[MAX_PATH]{}, name[128]{}; GetModuleFileNameW(self, dir, MAX_PATH); auto* slash = wcsrchr(dir, L'\\');
   if (!slash) return; slash[1] = 0; SYSTEMTIME st; GetLocalTime(&st);
   swprintf_s(name, L"notes-%04u%02u%02u-%02u%02u%02u-%03u", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute,
              st.wSecond, st.wMilliseconds);
   const auto pfx = std::wstring(dir) + name;
   const bool log_ok = save_surface_bmp(device, canvas, (pfx + L"-canvas.bmp").c_str());
   auto* phys = physical_backbuffer();
   const bool phys_ok = save_surface_bmp(device, phys, (pfx + L"-output.bmp").c_str()); WHEN(phys, phys->Release());
   log("NOTE capture %ls: main canvas=%s, physical output=%s", pfx.c_str(), log_ok ? "OK" : "FAILED",
       phys_ok ? "OK" : "FAILED"))
FN(static HRESULT canvas_buffer(IDirect3DSurface9** out),
   return make_canvas() ? (canvas->AddRef(), *out = canvas, D3D_OK) : D3DERR_NOTAVAILABLE)
static HK(get_buffer,
          (IDirect3DDevice9Ex * o, UINT ch, UINT idx, D3DBACKBUFFER_TYPE t, IDirect3DSurface9** out)->HRESULT,
          return (!internal_call && o == device && !ch && !idx && t == D3DBACKBUFFER_TYPE_MONO && out)
                     ? canvas_buffer(out)
                     : orig_vfn<HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9Ex*, UINT, UINT, D3DBACKBUFFER_TYPE,
                                                            IDirect3DSurface9**)>(o, 18)(o, ch, idx, t, out));
static HK(chain_buffer, (IDirect3DSwapChain9 * o, UINT idx, D3DBACKBUFFER_TYPE t, IDirect3DSurface9** out)->HRESULT,
          return (!internal_call && !idx && t == D3DBACKBUFFER_TYPE_MONO && out &&
                  std::find(main_chains.begin(), main_chains.end(), o) != main_chains.end())
                     ? canvas_buffer(out)
                     : orig_vfn<HRESULT(STDMETHODCALLTYPE*)(IDirect3DSwapChain9*, UINT, D3DBACKBUFFER_TYPE,
                                                            IDirect3DSurface9**)>(o, 5)(o, idx, t, out));
static HK(chain_release, (IDirect3DSwapChain9 * o)->ULONG,
          const ULONG rem = orig_vfn<ULONG(STDMETHODCALLTYPE*)(IDirect3DSwapChain9*)>(o, 2)(o);
          WHEN(!rem, main_chains.erase(std::remove(main_chains.begin(), main_chains.end(), o), main_chains.end()));
          return rem);
static HK(get_chain, (IDirect3DDevice9Ex * o, UINT idx, IDirect3DSwapChain9** out)->HRESULT,
          if (!internal_call && o == device &&
              routing::reject_auxiliary_chain(reinterpret_cast<uintptr_t>(_ReturnAddress()),
                                              idx)) return D3DERR_INVALIDCALL;
          const HRESULT hr = orig_vfn<HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9Ex*, UINT, IDirect3DSwapChain9**)>(
              o, 14)(o, idx, out);
          WHEN(!internal_call && SUCCEEDED(hr) && out && *out && o == device && !idx,
               (hook_method(*out, 10, 5, reinterpret_cast<void*>(chain_buffer)),
                hook_method(*out, 10, 2, reinterpret_cast<void*>(chain_release)),
                WHEN(std::find(main_chains.begin(), main_chains.end(), *out) == main_chains.end(),
                     main_chains.push_back(*out))));
          return hr);
FN(static void force_windowed_presentation(D3DPRESENT_PARAMETERS* pp, const char* where),
   WHEN(pp&& routing::requested() && !pp->Windowed,
        (pp->Windowed = TRUE, pp->FullScreen_RefreshRateInHz = 0,
         log("Routed mode keeps the source device windowed at %s; destinations own scanout", where))))
struct MainParameters {
    D3DPRESENT_PARAMETERS* pp;
    D3DDISPLAYMODEEX* mode;
    UINT w, h;
    MainParameters(D3DPRESENT_PARAMETERS* p, D3DDISPLAYMODEEX* m)
        : pp(p), mode(m), w(p->BackBufferWidth), h(p->BackBufferHeight) {
        p->BackBufferWidth = config.width, p->BackBufferHeight = config.height;
        p->FullScreen_RefreshRateInHz = p->Windowed ? 0 : config.refresh,
        p->PresentationInterval = D3DPRESENT_INTERVAL_ONE;
        WHEN(m && !p->Windowed, (m->Width = config.width, m->Height = config.height, m->RefreshRate = config.refresh));
    }
    FN(~MainParameters(), pp->BackBufferWidth = w; pp->BackBufferHeight = h;
       WHEN(mode, (mode->Width = w, mode->Height = h)))
};
FN(
    bool fit_output_window(HWND w, bool windowed, HMONITOR mon), RECT bef{},
    out{0, 0, LONG(config.width), LONG(config.height)}, aft{};
    if (!w || !GetClientRect(w, &bef) ||
        !AdjustWindowRectEx(&out, DWORD(GetWindowLongPtrW(w, GWL_STYLE)), GetMenu(w) != nullptr,
                            DWORD(GetWindowLongPtrW(w, GWL_EXSTYLE)))) return false;
    LONG x = 0, y = 0; if (!windowed) {
        MONITORINFO mi{sizeof(mi)};
        if ((!mon || !GetMonitorInfoW(mon, &mi)) &&
            !GetMonitorInfoW(MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST), &mi))
            return false;
        x = mi.rcMonitor.left + out.left, y = mi.rcMonitor.top + out.top;
    } if (!SetWindowPos(w, nullptr, x, y, out.right - out.left, out.bottom - out.top,
                        SWP_NOZORDER | SWP_NOACTIVATE |
                            (windowed ? SWP_NOMOVE : 0))) return log("ERROR: main window resize failed: %lu",
                                                                     GetLastError()),
                       false;
    if (!GetClientRect(w, &aft)) return false;
    log("Main input client (%s): %ldx%ld -> %ldx%ld; requested %ux%u", windowed ? "windowed" : "fullscreen",
        bef.right - bef.left, bef.bottom - bef.top, aft.right - aft.left, aft.bottom - aft.top, config.width,
        config.height);
    const LONG cw = aft.right - aft.left, ch = aft.bottom - aft.top;
    return windowed ? (cw > 0 && ch > 0 && cw <= LONG(config.width) && ch <= LONG(config.height))
                    : (cw == LONG(config.width) && ch == LONG(config.height)))
FN(static void fit_main_window(D3DPRESENT_PARAMETERS* pp),
   main_window = pp->hDeviceWindow ? pp->hDeviceWindow : main_window;
   WHEN(!fit_output_window(main_window, pp->Windowed != FALSE, main_monitor),
        log("ERROR: main input client does not match physical output; check window sizing overrides")))
FN(static HRESULT reset_main(D3DPRESENT_PARAMETERS* pp, D3DDISPLAYMODEEX* m, const char* nm, auto fn),
   routing::on_before_reset();
   release_canvas(); main_chains.clear(); force_windowed_presentation(pp, nm); MainParameters adj(pp, m);
   HRESULT hr = (InternalCall{}, fn()); log("%s returned %08lx", nm, hr);
   return FAILED(hr) ? hr
                     : (fit_main_window(pp), !make_canvas() ? D3DERR_NOTAVAILABLE : (routing::on_device_ready(), hr)))
static HK(reset_ex, (IDirect3DDevice9Ex * o, D3DPRESENT_PARAMETERS* pp, D3DDISPLAYMODEEX* m)->HRESULT,
          auto orig = orig_vfn<HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9Ex*, D3DPRESENT_PARAMETERS*,
                                                           D3DDISPLAYMODEEX*)>(o, 132);
          return (o != device || !pp) ? orig(o, pp, m) : reset_main(pp, m, "ResetEx", [&] {
              return orig(o, pp, pp->Windowed ? nullptr : m);
          }));
static HK(reset, (IDirect3DDevice9Ex * o, D3DPRESENT_PARAMETERS* pp)->HRESULT,
          auto orig = orig_vfn<HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9Ex*, D3DPRESENT_PARAMETERS*)>(o, 16);
          return (o != device || !pp) ? orig(o, pp) : reset_main(pp, nullptr, "Reset", [&] { return orig(o, pp); }));
static HK(create_device,
          (IDirect3D9Ex * o, UINT ad, D3DDEVTYPE t, HWND w, DWORD fl, D3DPRESENT_PARAMETERS* pp, D3DDISPLAYMODEEX* m,
           IDirect3DDevice9Ex** out)
              ->HRESULT,
          auto orig =
              orig_vfn<HRESULT(STDMETHODCALLTYPE*)(IDirect3D9Ex*, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS*,
                                                   D3DDISPLAYMODEEX*, IDirect3DDevice9Ex**)>(o, 20);
          if (!pp || !out || pp->BackBufferWidth != 3840 || pp->BackBufferHeight != 2160) return orig(o, ad, t, w, fl,
                                                                                                      pp, m, out);
          logical_width = pp->BackBufferWidth; logical_height = pp->BackBufferHeight;
          force_windowed_presentation(pp, "device creation"); MainParameters adj(pp, m);
          log("CreateDeviceEx main: output %ux%u @ %u, windowed=%d", config.width, config.height, config.refresh,
              pp->Windowed);
          const HRESULT hr = orig(o, ad, t, w, fl, pp, pp->Windowed ? nullptr : m, out);
          if (FAILED(hr)) return log(
              "ERROR: CreateDeviceEx failed for %ux%u @ %u Hz (windowed=%u): %08lx; check display mode "
              "support and Spice overrides",
              config.width, config.height, config.refresh, unsigned(pp->Windowed), hr),
          hr;
          release_canvas(); main_chains.clear(); device = *out; routing::on_before_reset();
          main_window = pp->hDeviceWindow ? pp->hDeviceWindow : w; main_monitor = o->GetAdapterMonitor(ad);
          movie_canvas_slot = game && config.backgrounds.enabled()
                                  ? static_cast<IDirect3DSurface9* const*>(at(target::get().movie_canvas))
                                  : nullptr;
          const size_t slots[]{14, 18, 16, 132, 37, 43, 47, 48, 75, 76, 83, 94};
          void* const fns[]{get_chain, get_buffer, reset, reset_ex, set_render_target, clear,
                            set_mapped<D3DVIEWPORT9, 47, map_viewport>, get_mapped<D3DVIEWPORT9, 48, map_viewport>,
                            set_scissor_rect, get_mapped<RECT, 76, map_rect>, draw_primitive_up,
                            set_vertex_shader_constant_f};
          for (size_t i = 0; i < std::size(slots); ++i) hook_method(device, 134, slots[i], fns[i]);
          WHEN(movie_canvas_slot, hook_method(device, 134, 34, reinterpret_cast<void*>(stretch_rect)));
          WHEN(movie_canvas_slot || (game && (config.notes.enabled() || config.shutters.enabled())),
               hook_method(device, 134, 65, reinterpret_cast<void*>(set_texture)));
          if (!make_canvas()) return release_canvas(), device->Release(), device = *out = nullptr, D3DERR_NOTAVAILABLE;
          D3DDISPLAYMODE actual{}; routing::on_device_ready();
          WHEN(SUCCEEDED(device->GetDisplayMode(0, &actual)),
               log("Reported display mode: %ux%u @ %u", actual.Width, actual.Height, actual.RefreshRate));
          fit_main_window(pp); return hr);
FN(void wrap_factory(IDirect3D9Ex* factory), hook_method(factory, 22, 20, reinterpret_cast<void*>(create_device)))

namespace backgrounds {
using Microsoft::WRL::ComPtr;
using winrt::check_hresult;
using Clock = std::chrono::steady_clock;
namespace {
struct Crop {
    unsigned x, y, width, height;
    FN(Crop(unsigned w, unsigned h), WHEN(w < 2 || h < 2 || w > 16384 || h > 16384 || uint64_t(w) * h > 64000000,
                                          throw std::runtime_error("invalid background size"));
       width = std::max(1u, std::min(w, h * 16 / 9)); height = std::max(1u, std::min(h, w * 9 / 16));
       x = (w - width) / 2; y = (h - height) / 2)
};
FN(
    void load_image(const wchar_t* file, Frame& f), ComPtr<IWICImagingFactory> fac; ComPtr<IWICBitmapDecoder> dec;
    ComPtr<IWICBitmapSource> src; ComPtr<IWICBitmapClipper> clip; ComPtr<IWICBitmapScaler> sc;
    ComPtr<IWICFormatConverter> conv; UINT w = 0, h = 0;
    check_hresult(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fac)));
    const HRESULT hr = fac->CreateDecoderFromFilename(file, nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand,
                                                      &dec);
    if (SUCCEEDED(hr)) {
        ComPtr<IWICBitmapFrameDecode> frm;
        check_hresult(dec->GetFrame(0, &frm));
        check_hresult(frm->GetSize(&w, &h));
        src = frm;
    } else {
        const auto bytes = characters::read_file(file, 64 << 20);
        WHEN(!webp::has_riff_magic(bytes), check_hresult(hr));
        src = webp::decode_first_frame(fac.Get(), bytes, false, w, h);
    } const Crop c(w, h);
    f.width = std::min(c.width, 1920u); f.height = std::min(c.height, 1080u);
    f.pixels.resize(size_t(f.width) * f.height * 4); WICRect r{int(c.x), int(c.y), int(c.width), int(c.height)};
    check_hresult(fac->CreateBitmapClipper(&clip)); check_hresult(clip->Initialize(src.Get(), &r));
    check_hresult(fac->CreateBitmapScaler(&sc));
    check_hresult(sc->Initialize(clip.Get(), f.width, f.height, WICBitmapInterpolationModeFant));
    check_hresult(fac->CreateFormatConverter(&conv));
    check_hresult(conv->Initialize(sc.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0,
                                   WICBitmapPaletteTypeCustom));
    check_hresult(conv->CopyPixels(nullptr, f.width * 4, UINT(f.pixels.size()), f.pixels.data())))
FN(GUID decoder_profile(const GUID& c),
   const GUID* const tbl[]{&MFVideoFormat_H264,    &D3D11_DECODER_PROFILE_H264_VLD_NOFGT,
                           &MFVideoFormat_H264_ES, &D3D11_DECODER_PROFILE_H264_VLD_NOFGT,
                           &MFVideoFormat_HEVC,    &D3D11_DECODER_PROFILE_HEVC_VLD_MAIN,
                           &MFVideoFormat_HEVC_ES, &D3D11_DECODER_PROFILE_HEVC_VLD_MAIN,
                           &MFVideoFormat_VP90,    &D3D11_DECODER_PROFILE_VP9_VLD_PROFILE0,
                           &MFVideoFormat_VP80,    &D3D11_DECODER_PROFILE_VP8_VLD,
                           &MFVideoFormat_AV1,     &D3D11_DECODER_PROFILE_AV1_VLD_PROFILE0,
                           &MFVideoFormat_WVC1,    &D3D11_DECODER_PROFILE_VC1_VLD,
                           &MFVideoFormat_WMV3,    &D3D11_DECODER_PROFILE_VC1_VLD,
                           &MFVideoFormat_MPEG2,   &D3D11_DECODER_PROFILE_MPEG2_VLD,
                           &MFVideoFormat_MP4V,    &D3D11_DECODER_PROFILE_MPEG4PT2_VLD_ADVSIMPLE_NOGMC};
   for (size_t i = 0; i < std::size(tbl); i += 2) if (c == *tbl[i]) return *tbl[i + 1];
   throw std::runtime_error("unsupported GPU video codec"))
struct Video {
    struct Session {
        FN(Session(), check_hresult(MFStartup(MF_VERSION, MFSTARTUP_LITE)))
        FN(~Session(), MFShutdown())
    } session;
    transfer::Writer writer;
    ComPtr<IMFDXGIDeviceManager> manager;
    ComPtr<IMFSourceReader> reader;
    unsigned width{}, height{};
    RECT source{};
    bool bt709{}, full_range{}, configured{};
    static constexpr DWORD stream = DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
    FN(explicit Video(const wchar_t* file), UINT tok{}; ComPtr<IMFAttributes> opts; ComPtr<IMFMediaType> nat, out;
       GUID codec{}; UINT32 w{}, h{}; check_hresult(MFCreateDXGIDeviceManager(&tok, &manager));
       check_hresult(manager->ResetDevice(writer.decoder_device(), tok)); check_hresult(MFCreateAttributes(&opts, 3));
       check_hresult(opts->SetUnknown(MF_SOURCE_READER_D3D_MANAGER, manager.Get()));
       check_hresult(opts->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE));
       check_hresult(opts->SetUINT32(MF_READWRITE_D3D_OPTIONAL, FALSE));
       check_hresult(MFCreateSourceReaderFromURL(file, opts.Get(), &reader));
       check_hresult(reader->SetStreamSelection(DWORD(MF_SOURCE_READER_ALL_STREAMS), FALSE));
       check_hresult(reader->SetStreamSelection(stream, TRUE));
       check_hresult(reader->GetNativeMediaType(stream, 0, &nat)); check_hresult(nat->GetGUID(MF_MT_SUBTYPE, &codec));
       check_hresult(MFGetAttributeSize(nat.Get(), MF_MT_FRAME_SIZE, &w, &h));
       writer.require_decoder(decoder_profile(codec), w, h); check_hresult(MFCreateMediaType(&out));
       check_hresult(out->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
       check_hresult(out->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12));
       check_hresult(reader->SetCurrentMediaType(stream, nullptr, out.Get())); format())
    FN(void format(), ComPtr<IMFMediaType> type; GUID sub{}; UINT32 w{}, h{}, bytes{};
       check_hresult(reader->GetCurrentMediaType(stream, &type)); check_hresult(type->GetGUID(MF_MT_SUBTYPE, &sub));
       check_hresult(MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &w, &h));
       WHEN(sub != MFVideoFormat_NV12 || w > 4096 || h > 4096 || uint64_t(w) * h > 4096 * 2160,
            throw std::runtime_error("unsupported video format"));
       MFVideoArea vis{};
       WHEN(FAILED(type->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE, reinterpret_cast<BYTE*>(&vis), sizeof(vis), &bytes)) ||
                bytes != sizeof(vis) || vis.OffsetX.value < 0 || vis.OffsetY.value < 0 || vis.Area.cx < 2 ||
                vis.Area.cy < 2 || unsigned(vis.Area.cx) > w || unsigned(vis.Area.cy) > h ||
                unsigned(vis.OffsetX.value) > w - vis.Area.cx || unsigned(vis.OffsetY.value) > h - vis.Area.cy,
            (vis = {}, vis.Area = {LONG(w), LONG(h)}));
       Crop c(vis.Area.cx, vis.Area.cy); c.x += vis.OffsetX.value; c.y += vis.OffsetY.value;
       RECT area{LONG(c.x), LONG(c.y), LONG(c.x + c.width), LONG(c.y + c.height)};
       const bool hd = MFGetAttributeUINT32(type.Get(), MF_MT_YUV_MATRIX,
                                            h >= 720 ? MFVideoTransferMatrix_BT709 : MFVideoTransferMatrix_BT601) ==
                       MFVideoTransferMatrix_BT709;
       const bool full = MFGetAttributeUINT32(type.Get(), MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235) ==
                         MFNominalRange_0_255;
       WHEN(configured &&
                (w != width || h != height || !EqualRect(&source, &area) || hd != bt709 || full != full_range),
            throw std::runtime_error("video format changed"));
       width = w; height = h; source = area; bt709 = hd; full_range = full)
    FN(int convert(transfer::Queue& q, IMFSample* sample), ComPtr<IMFMediaBuffer> buf; ComPtr<IMFDXGIBuffer> surf;
       ComPtr<ID3D11Texture2D> tex; UINT slice{}; check_hresult(sample->GetBufferByIndex(0, &buf));
       check_hresult(buf.As(&surf)); check_hresult(surf->GetResource(IID_PPV_ARGS(&tex)));
       check_hresult(surf->GetSubresourceIndex(&slice)); D3D11_TEXTURE2D_DESC d{}; tex->GetDesc(&d);
       WHEN(!transfer::decoder_surface(d, slice, width, height),
            throw std::runtime_error("expected a hardware NV12 decoder surface"));
       WHEN(!configured, (writer.open(q, width, height, source, bt709, full_range), configured = true,
                          log("Background: DXVA NV12 decoder surface %ux%u, GPU processing to %ux%u", d.Width, d.Height,
                              q.width, q.height)));
       return writer.convert(q, tex.Get(), slice))
};
} // namespace

struct Stream::State {
    std::mutex mutex;
    std::condition_variable wake;
    std::atomic_bool cancelled{}, failed{};
    bool fresh = false;
    Frame latest;
    transfer::Queue queue;
    FN(bool wait(Clock::time_point until), std::unique_lock lk(mutex);
       return wake.wait_until(lk, until, [this] { return cancelled.load(); }))
    FN(
        void decode(const std::wstring& file),
        WHEN(!std::filesystem::is_regular_file(file), throw std::runtime_error("missing background"));
        if (kind(file) == Kind::Image) {
            Frame f;
            load_image(file.c_str(), f);
            std::lock_guard g(mutex);
            return std::swap(latest, f), (void)(fresh = true);
        } WHEN(kind(file) != Kind::Video, throw std::runtime_error("unknown format"));
        Video vid(file.c_str()); Clock::time_point start, rep = Clock::now(); LONGLONG first = 0, end = 0;
        bool started = false; unsigned empty = 0, samples = 0; double read_ms = 0, xfer_ms = 0; while (!cancelled) {
            ComPtr<IMFSample> smp;
            DWORD flags{};
            LONGLONG ts{};
            const auto r0 = Clock::now();
            {
                profile::Scope span{"Video read"};
                check_hresult(vid.reader->ReadSample(Video::stream, 0, nullptr, &flags, &ts, &smp));
            }
            const auto r1 = Clock::now();
            WHEN(flags & MF_SOURCE_READERF_ERROR, throw std::runtime_error("decoder error"));
            WHEN(flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED, vid.format());
            if (smp) {
                empty = 0, WHEN(!started, (first = ts, start = Clock::now(), started = true));
                LONGLONG dur = 0;
                smp->GetSampleDuration(&dur);
                WHEN(ts < first || ts - first > 864000000000LL, throw std::runtime_error("invalid video timestamp"));
                const auto off = (ts - first) / 10;
                end = off + std::clamp<LONGLONG>(dur / 10, 1000, 1000000);
                const auto t0 = Clock::now();
                const int slot = (profile::Scope{"Worker transfer"}, vid.convert(queue, smp.Get()));
                const auto done = Clock::now();
                if (wait(start + std::chrono::microseconds(off)))
                    return WHEN(slot >= 0, queue.available[slot] = true);
                transfer::Writer::publish(queue, slot);
                using Ms = std::chrono::duration<double, std::milli>;
                read_ms += Ms(r1 - r0).count(), xfer_ms += Ms(done - t0).count(), ++samples;
                WHEN(done - rep >= std::chrono::seconds(5),
                     (log("Background worker: %u samples, avg read %.3f ms, transfer %.3f ms", samples,
                          read_ms / samples, xfer_ms / samples),
                      samples = 0, read_ms = xfer_ms = 0, rep = done));
            } else
                WHEN(++empty > 256, throw std::runtime_error("no video samples"));
            if (flags & MF_SOURCE_READERF_ENDOFSTREAM) {
                WHEN(!started, throw std::runtime_error("empty video"));
                if (wait(start + std::chrono::microseconds(std::max<LONGLONG>(end, 16000))))
                    return;
                PROPVARIANT z{};
                z.vt = VT_I8, check_hresult(vid.reader->SetCurrentPosition(GUID_NULL, z)), started = false;
            }
        })
};
Stream::Stream(const std::wstring& path) : state(std::make_shared<State>()) {
    WHEN(kind(path) == Kind::Video, (reader = std::make_unique<transfer::Reader>(), state->queue.enabled = true));
    std::thread([s = state, path] {
        try {
            winrt::init_apartment();
            struct Apt {
                FN(~Apt(), winrt::uninit_apartment())
            } apt;
            s->decode(path);
        } catch (const winrt::hresult_error& e) {
            log("Background: media error %08lx, keeping original", long(e.code())), s->failed = true;
        } catch (const std::exception& e) {
            log("Background: %s, keeping original", e.what()), s->failed = true;
        } catch (...) {
            s->failed = true;
        }
    }).detach();
}
FN(Stream::~Stream(), state->cancelled = true; state->queue.enabled = false; state->wake.notify_one())
FN(bool Stream::take(Frame& f), std::lock_guard g(state->mutex);
   return state->fresh && (std::swap(f, state->latest), state->fresh = false, true))
FN(bool Stream::failed() const, return state->failed)
FN(HRESULT Stream::advance(IDirect3DDevice9* dev),
   return reader ? reader->advance(dev, state->queue) : (take(still) ? texture.upload(dev, still) : S_FALSE))
FN(IDirect3DTexture9* Stream::get() const, return reader ? reader->get() : texture.get())
FN(IDirect3DSurface9* Stream::surface() const, return reader ? reader->surface() : texture.surface())
FN(bool Stream::shared() const, return reader && state->queue.enabled && reader->get())
FN(HRESULT FrameUpload::upload(IDirect3DDevice9* dev, const Frame& f),
   if (!f.width || !f.height || f.width > 1920 || f.height > 1080 ||
       f.pixels.size() != size_t(f.width) * f.height * 4) return E_INVALIDARG;
   WHEN(f.width != width || f.height != height, (*this = {}, width = f.width, height = f.height)); HRESULT hr = S_OK;
   if (!display &&
       (FAILED(hr = dev->CreateTexture(width, height, 1, 0, D3DFMT_X8R8G8B8, D3DPOOL_DEFAULT, &display, nullptr)) ||
        FAILED(hr = display->GetSurfaceLevel(0, &level0)))) return hr;
   auto& src = staging[next]; D3DLOCKED_RECT dst{};
   if ((!src &&
        FAILED(hr = dev->CreateTexture(width, height, 1, 0, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &src, nullptr))) ||
       FAILED(hr = src->LockRect(0, &dst, nullptr, 0))) return hr;
   for (unsigned y = 0, stride = width * 4; y < height; ++y)
       memcpy(static_cast<BYTE*>(dst.pBits) + y * dst.Pitch, f.pixels.data() + size_t(y) * stride, stride);
   return FAILED(hr = src->UnlockRect(0))
              ? hr
              : (next = (next + 1) % staging.size(), dev->UpdateTexture(src.Get(), display.Get())))

namespace {
Detector detector;
Scene current = Scene::None;
std::unique_ptr<Stream> stream;
unsigned uploads = 0, slow_current = 0, slow_next = 0, slow_other = 0;
bool uploaded = false, previous_upload = false, displayed = false;
double upload_total = 0, upload_max = 0;
IDirect3DBaseTexture9* picture = nullptr;
FN(void stop(), stream.reset(); displayed = false; picture = nullptr)
template <class T>
FN(T bfield(uintptr_t va), return *static_cast<T*>(at(va)))
FN(
    IDirect3DBaseTexture9* scene_picture(Scene sc), using namespace target::layout; const auto& p = target::get();
    const uint16_t* reg = sc == Scene::Gameplay ? bfield<const uint16_t*>(p.song_picture) : nullptr;
    if (sc == Scene::Result) if (auto* nms = bfield<void*>(p.texture_names)) {
        auto* rec = reinterpret_cast<const uint8_t**(__fastcall*)(void*, const char*)>(at(p.texture_lookup))(
            nms, "COM_BACKALL00");
        const auto id = (rec && *rec) ? *reinterpret_cast<const uint64_t*>(*rec + region_index) : 0;
        reg = id ? static_cast<const uint16_t*>(at(p.texture_regions + id % region_count * region_stride)) : reg;
    } auto* h = (reg && *reg && *reg != 0xffff) ? bfield<const uint8_t*>(p.texture_handles + *reg * sizeof(void*))
                                                : nullptr;
    auto* own = h ? *reinterpret_cast<const uint8_t* const*>(h + texture_owner) : nullptr;
    return own ? *reinterpret_cast<IDirect3DBaseTexture9* const*>(own + texture_object) : nullptr)
} // namespace

FN(void reset(), current = Scene::None; detector = {}; stop())
FN(
    void update(), const auto& p = target::get(); const auto* own = bfield<const uint8_t*>(p.selection_owner);
    const auto sc = detector.sample(bfield<int>(p.attract_state) != 0, own != nullptr,
                                    own ? *reinterpret_cast<const int*>(own + target::layout::selection::stage) : 0,
                                    bfield<int>(p.play_sequence), bfield<unsigned>(p.play_frame),
                                    bfield<unsigned>(p.result_state), bfield<uint8_t>(p.play_panel) != 0, seconds());
    if (sc == current) return; stop(); current = sc; WHEN(sc == Scene::Gameplay, profile::gameplay());
    if (sc == Scene::None) return; const auto& paths = config.backgrounds;
    const bool p2 = !bfield<uint8_t>(p.player_active) && bfield<uint8_t>(p.player_active + 1),
    rookie = bfield<uint8_t>(p.chart_rookie) != 0;
    const auto lvl = bfield<unsigned>(p.chart_level + (p2 ? target::layout::chart_player_stride : 0));
    const auto& path = sc == Scene::Songs      ? paths.songs
                       : sc == Scene::Gameplay ? paths.for_chart(lvl, rookie)
                                               : paths.result;
    WHEN(sc == Scene::Gameplay,
         log("Background: P%u chart %u rookie=%d override=%d", p2 ? 2u : 1u, lvl, rookie, &path != &paths.gameplay));
    if (path.empty()) return; picture = scene_picture(sc); try {
        stream = std::make_unique<Stream>(path);
        log("Background: loading %s", sc == Scene::Songs      ? "song selection"
                                      : sc == Scene::Gameplay ? "gameplay"
                                                              : "score result");
    } catch (...) { log("Background: could not start decoder, keeping original"); })
FN(IDirect3DBaseTexture9* substitute(IDirect3DBaseTexture9* orig),
   return (stream && stream->get() &&
           (orig == picture ||
            (current == Scene::Gameplay && orig == bfield<IDirect3DBaseTexture9*>(target::get().movie_texture))))
              ? stream->get()
              : orig)
FN(void record_gap(double sec), WHEN(config.refresh && sec * config.refresh > 1.5, ++(uploaded          ? slow_current
                                                                                      : previous_upload ? slow_next
                                                                                                        : slow_other));
   previous_upload = uploaded; uploaded = false)
FN(void report_uploads(),
   WHEN(uploads, log("Background: %u uploads, avg %.3f ms, max %.3f ms; gaps >1.5 refresh intervals: upload %u, next "
                     "%u, other %u",
                     uploads, upload_total * 1000 / uploads, upload_max * 1000, slow_current, slow_next, slow_other));
   uploads = slow_current = slow_next = slow_other = 0; upload_total = upload_max = 0)
FN(
    static bool advance_stream(IDirect3DDevice9* dev), if (!stream) return false;
    if (stream->failed()) return log("Background: media unavailable or unsupported, keeping original"), stop(), false;
    const double t0 = seconds(); const HRESULT hr = stream->advance(dev);
    WHEN(hr == S_OK && profile::recording(), profile::record("Video accepted", t0, seconds())); if (hr != S_FALSE) {
        if (FAILED(hr))
            return log("Background: texture upload failed (%08lx), keeping original", hr), stop(), false;
        const double dt = seconds() - t0;
        ++uploads, uploaded = true, upload_total += dt, upload_max = std::max(upload_max, dt);
        if (!displayed) {
            D3DSURFACE_DESC d{};
            stream->get()->GetLevelDesc(0, &d);
            log("Background: ready %u x %u (main, picture=%d, transfer=%s)", d.Width, d.Height, picture != nullptr,
                stream->shared() ? "shared GPU" : "staging");
            displayed = true;
        }
    } return true)
FN(IDirect3DTexture9* replacement(IDirect3DDevice9* dev), return advance_stream(dev) ? stream->get() : nullptr)
FN(IDirect3DSurface9* replacement_surface(IDirect3DDevice9* dev),
   return advance_stream(dev) ? stream->surface() : nullptr)
} // namespace backgrounds

namespace characters {
namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;
using winrt::check_hresult;
namespace {
FN(HMODULE d3dx(), static auto lib = LoadLibraryExW(L"d3dx9_43.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32); return lib)
struct ImageInfo {
    UINT width, height, depth, levels;
    D3DFORMAT format;
    D3DRESOURCETYPE type;
    int imageFormat;
};
} // namespace

FN(void TextureBudget::inspect_pmx(const Bytes& data, unsigned& width, unsigned& height),
   using GetInfo = HRESULT(WINAPI*)(const void*, UINT, ImageInfo*);
   static auto info = d3dx() ? reinterpret_cast<GetInfo>(GetProcAddress(d3dx(), "D3DXGetImageInfoFromFileInMemory"))
                             : nullptr;
   ImageInfo img{}; WHEN(!info || data.empty() || data.size() > UINT_MAX ||
                             FAILED(info(data.data(), UINT(data.size()), &img)) || img.type != D3DRTYPE_TEXTURE,
                         throw std::runtime_error("unavailable D3DX9 or unsupported diffuse texture"));
   width = img.width; height = img.height; fit(width, height))
FN(void TextureBudget::prepare_png(Bytes& data),
   WHEN(data.size() < 33 || data.size() > UINT_MAX || memcmp(data.data(), "\x89PNG\r\n\x1a\n", 8),
        throw std::runtime_error("expected PNG texture"));
   ComPtr<IWICImagingFactory> fac; ComPtr<IWICStream> src; ComPtr<IWICBitmapDecoder> dec;
   ComPtr<IWICBitmapFrameDecode> frm; UINT w, h;
   check_hresult(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fac)));
   check_hresult(fac->CreateStream(&src)); check_hresult(src->InitializeFromMemory(data.data(), UINT(data.size())));
   check_hresult(fac->CreateDecoderFromStream(src.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &dec));
   check_hresult(dec->GetFrame(0, &frm)); check_hresult(frm->GetSize(&w, &h)); const UINT ow = w, oh = h;
   if (fit(w, h); ow == w && oh == h) return; ComPtr<IWICBitmapScaler> sc; ComPtr<IStream> out;
   ComPtr<IWICBitmapEncoder> enc; ComPtr<IWICBitmapFrameEncode> dst; auto fmt = GUID_WICPixelFormat32bppBGRA;
   STATSTG st{}; check_hresult(fac->CreateBitmapScaler(&sc));
   check_hresult(sc->Initialize(frm.Get(), w, h, WICBitmapInterpolationModeFant));
   check_hresult(CreateStreamOnHGlobal(nullptr, TRUE, &out));
   check_hresult(fac->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc));
   check_hresult(enc->Initialize(out.Get(), WICBitmapEncoderNoCache));
   check_hresult(enc->CreateNewFrame(&dst, nullptr)); check_hresult(dst->Initialize(nullptr));
   check_hresult(dst->SetSize(w, h)); check_hresult(dst->SetPixelFormat(&fmt));
   check_hresult(dst->WriteSource(sc.Get(), nullptr)); check_hresult(dst->Commit()); check_hresult(enc->Commit());
   check_hresult(out->Stat(&st, STATFLAG_NONAME));
   WHEN(!st.cbSize.QuadPart || st.cbSize.QuadPart > (80u << 20), throw std::runtime_error("invalid scaled image size"));
   Bytes resized(st.cbSize.LowPart); ULONG read = 0; check_hresult(out->Seek({}, STREAM_SEEK_SET, nullptr));
   check_hresult(out->Read(resized.data(), ULONG(resized.size()), &read));
   WHEN(read != resized.size(), throw std::runtime_error("incomplete scaled image")); data.swap(resized))

namespace {
namespace L = target::layout::characters;
using namespace winrt::Windows::Data::Json;
FN(void req_pmx(bool ok), WHEN(!ok, throw std::runtime_error("PMX resource creation failed")))
struct PmxModel {
    Mesh mesh;
    std::vector<ComPtr<IDirect3DTexture9>> textures;
    ComPtr<IDirect3DVertexBuffer9> vertices;
    ComPtr<IDirect3DIndexBuffer9> indices;
    UINT vertex_count{};
    bool failed = false;
    template <class Buf, class T>
    FN(static void upload(Buf* buf, std::vector<T>& in), void* dst = nullptr;
       req_pmx(SUCCEEDED(buf->Lock(0, 0, &dst, 0))); memcpy(dst, in.data(), in.size() * sizeof(T));
       req_pmx(SUCCEEDED(buf->Unlock())); std::vector<T>().swap(in))
    FN(
        void load(IDirect3DDevice9* d, const fs::path& file),
        mesh = parse_pmx(read_file(file, 128 << 20), file.parent_path());
        textures.resize(mesh.textures.size());
        using LoadTex = HRESULT(WINAPI*)(IDirect3DDevice9*, const void*, UINT, UINT, UINT, UINT, DWORD, D3DFORMAT,
                                         D3DPOOL, DWORD, DWORD, D3DCOLOR, void*, void*, IDirect3DTexture9**);
        static auto create = d3dx() ? reinterpret_cast<LoadTex>(GetProcAddress(d3dx(),
                                                                               "D3DXCreateTextureFromFileInMemoryEx"))
                                    : nullptr;
        size_t rem = 128 << 20; TextureBudget budget; for (const auto& p : mesh.materials) {
            if (p.texture < 0 || p.color[3] == 0 || !p.count || textures[p.texture])
                continue;
            req_pmx(create != nullptr);
            auto data = read_file(mesh.textures[p.texture], rem);
            rem -= data.size();
            UINT w, h;
            budget.inspect_pmx(data, w, h);
            req_pmx(SUCCEEDED(create(d, data.data(), unsigned(data.size()), w, h, 1, 0, D3DFMT_A8R8G8B8,
                                     D3DPOOL_DEFAULT, UINT(-1), UINT(-1), 0, nullptr, nullptr, &textures[p.texture])));
        } vertex_count = UINT(mesh.vertices.size());
        req_pmx(SUCCEEDED(d->CreateVertexBuffer(UINT(vertex_count * sizeof(Vertex)), D3DUSAGE_WRITEONLY,
                                                D3DFVF_XYZ | D3DFVF_NORMAL | D3DFVF_TEX1, D3DPOOL_DEFAULT, &vertices,
                                                nullptr)));
        req_pmx(SUCCEEDED(d->CreateIndexBuffer(UINT(mesh.indices.size() * sizeof(unsigned)), D3DUSAGE_WRITEONLY,
                                               D3DFMT_INDEX32, D3DPOOL_DEFAULT, &indices, nullptr)));
        upload(vertices.Get(), mesh.vertices); upload(indices.Get(), mesh.indices))
};
PmxModel pmx_models[std::size(names)];
struct ImageModel {
    ComPtr<IDirect3DTexture9> texture;
    float half_width{}, half_height{};
    unsigned width{}, height{};
    bool failed = false;
    FN(
        void load(IDirect3DDevice9* d, const fs::path& file),
        struct Com {
            HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            FN(~Com(), WHEN(SUCCEEDED(hr), CoUninitialize()))
        } com;
        auto data = read_file(file, 64 << 20);
        WHEN(data.empty() || data.size() > UINT_MAX, throw std::runtime_error("invalid image size"));
        ComPtr<IWICImagingFactory> fac; ComPtr<IWICBitmapSource> orig; UINT w = 0, h = 0;
        check_hresult(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fac)));
        if (webp::has_riff_magic(data)) { orig = webp::decode_first_frame(fac.Get(), data, false, w, h); } else {
            ComPtr<IWICStream> stream;
            ComPtr<IWICBitmapDecoder> dec;
            ComPtr<IWICBitmapFrameDecode> frm;
            check_hresult(fac->CreateStream(&stream));
            check_hresult(stream->InitializeFromMemory(data.data(), UINT(data.size())));
            check_hresult(fac->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &dec));
            check_hresult(dec->GetFrame(0, &frm));
            check_hresult(frm->GetSize(&w, &h));
            orig = frm;
        } const UINT ow = w,
        oh = h;
        TextureBudget budget; budget.fit(w, h); ComPtr<IWICBitmapSource> src = orig; if (w != ow || h != oh) {
            ComPtr<IWICBitmapScaler> sc;
            check_hresult(fac->CreateBitmapScaler(&sc));
            check_hresult(sc->Initialize(orig.Get(), w, h, WICBitmapInterpolationModeFant));
            src = sc;
        } ComPtr<IWICFormatConverter>
            conv;
        check_hresult(fac->CreateFormatConverter(&conv));
        check_hresult(conv->Initialize(src.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0,
                                       WICBitmapPaletteTypeCustom));
        const UINT stride = w * 4; std::vector<uint8_t> pixels(size_t(stride) * h);
        check_hresult(conv->CopyPixels(nullptr, stride, UINT(pixels.size()), pixels.data())); InternalCall bypass;
        ComPtr<IDirect3DTexture9> sys, gpu;
        check_hresult(d->CreateTexture(w, h, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &sys, nullptr));
        check_hresult(d->CreateTexture(w, h, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &gpu, nullptr));
        D3DLOCKED_RECT lk{}; check_hresult(sys->LockRect(0, &lk, nullptr, 0)); for (UINT y = 0; y < h; ++y)
            memcpy(static_cast<uint8_t*>(lk.pBits) + size_t(y) * lk.Pitch, pixels.data() + size_t(y) * stride, stride);
        check_hresult(sys->UnlockRect(0)); check_hresult(d->UpdateTexture(sys.Get(), gpu.Get()));
        texture = std::move(gpu); const float ext = float(std::max(w, h)); half_width = float(w) / ext;
        half_height = float(h) / ext; width = w; height = h)
};
ImageModel image_models[std::size(names)];
ComPtr<IDirect3DSurface9> pmx_depth;
ComPtr<IDirect3DStateBlock9> pmx_state;

FN(
    bool render_pmx(IDirect3DDevice9* d, const PmxModel& model, const float* m, Placement pl), D3DVIEWPORT9 vp{};
    D3DSURFACE_DESC desc{}, prev{}; ComPtr<IDirect3DSurface9> rt, old_depth;
    if (FAILED(d->GetViewport(&vp)) || !vp.Width || !vp.Height || FAILED(d->GetRenderTarget(0, &rt)) ||
        FAILED(rt->GetDesc(&desc)) || uint64_t(desc.Width) * desc.Height > 4096u * 4096u ||
        desc.MultiSampleType != D3DMULTISAMPLE_NONE) return false;
    if ((!pmx_depth || FAILED(pmx_depth->GetDesc(&prev)) || prev.Width != desc.Width || prev.Height != desc.Height ||
         prev.MultiSampleType != desc.MultiSampleType || prev.MultiSampleQuality != desc.MultiSampleQuality) &&
        (pmx_depth.Reset(),
         FAILED(d->CreateDepthStencilSurface(desc.Width, desc.Height, D3DFMT_D16, desc.MultiSampleType,
                                             desc.MultiSampleQuality, TRUE, &pmx_depth, nullptr)))) return false;
    req_pmx(SUCCEEDED(!pmx_state ? d->CreateStateBlock(D3DSBT_ALL, &pmx_state) : pmx_state->Capture()));
    d->GetDepthStencilSurface(&old_depth); struct Guard {
        IDirect3DDevice9* d;
        IDirect3DSurface9* old;
        FN(~Guard(), d->SetDepthStencilSurface(old); WHEN(pmx_state, SUCCEEDED(pmx_state->Apply())))
    } guard{d, old_depth.Get()};
    if (FAILED(d->SetDepthStencilSurface(pmx_depth.Get())) ||
        FAILED(d->Clear(0, nullptr, D3DCLEAR_ZBUFFER, 0, 1, 0))) return false;
    d->SetVertexShader(nullptr); d->SetPixelShader(nullptr); d->SetFVF(D3DFVF_XYZ | D3DFVF_NORMAL | D3DFVF_TEX1);
    if (FAILED(d->SetStreamSource(0, model.vertices.Get(), 0, sizeof(Vertex))) ||
        FAILED(d->SetIndices(model.indices.Get()))) return false;
    static constexpr DWORD rs0[]{D3DRS_ZENABLE, 1, D3DRS_ZWRITEENABLE, 1, D3DRS_ZFUNC, D3DCMP_LESSEQUAL, D3DRS_LIGHTING,
                                 0, D3DRS_STENCILENABLE, 0, D3DRS_FOGENABLE, 0, D3DRS_COLORWRITEENABLE, 15,
                                 D3DRS_ALPHATESTENABLE, 1, D3DRS_ALPHAREF, 32};
    static constexpr DWORD rs1[]{
        D3DRS_ALPHAFUNC, D3DCMP_GREATER, D3DRS_ALPHABLENDENABLE, 1, D3DRS_BLENDOP, D3DBLENDOP_ADD, D3DRS_SRCBLEND,
        D3DBLEND_SRCALPHA, D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA, D3DRS_SEPARATEALPHABLENDENABLE, 1, D3DRS_BLENDOPALPHA,
        D3DBLENDOP_ADD, D3DRS_SRCBLENDALPHA, D3DBLEND_ONE, D3DRS_DESTBLENDALPHA, D3DBLEND_INVSRCALPHA};
    for (size_t i = 0; i < std::size(rs0); i += 2) d->SetRenderState(D3DRENDERSTATETYPE(rs0[i]), rs0[i + 1]),
    d->SetRenderState(D3DRENDERSTATETYPE(rs1[i]), rs1[i + 1]);
    d->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR); d->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    d->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE); static constexpr DWORD tss[]{
        D3DTSS_TEXCOORDINDEX, 0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE, D3DTSS_COLORARG1, D3DTA_TFACTOR,
        D3DTSS_COLORARG2, D3DTA_TEXTURE, D3DTSS_ALPHAARG1, D3DTA_TFACTOR, D3DTSS_ALPHAARG2, D3DTA_TEXTURE};
    for (size_t i = 0; i < std::size(tss); i += 2)
        d->SetTextureStageState(0, D3DTEXTURESTAGESTATETYPE(tss[i]), tss[i + 1]);
    d->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    d->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    const float t = float(std::fmod(seconds(), 120.0)), ang = .12f * std::sin(t * 1.5707963f), c = std::cos(ang),
    s = std::sin(ang);
    D3DMATRIX id{}, world{}, proj{}; id._11 = id._22 = id._33 = id._44 = 1; world = proj = id; world._11 = c;
    world._13 = -s; world._31 = s; world._33 = c; world._42 = .018f * std::sin(t * 3.1415926f);
    const PmxFrame frm(model.mesh.half_width, model.mesh.half_height, m[0], m[5], m[12], m[13]); proj._11 = frm.sx;
    proj._22 = frm.sy; proj._41 = frm.x; proj._42 = frm.y; pl.apply(&proj._11); proj._33 = .25f; proj._43 = .5f;
    d->SetTransform(D3DTS_WORLD, &world); d->SetTransform(D3DTS_VIEW, &id); d->SetTransform(D3DTS_PROJECTION, &proj);
    unsigned off = 0; for (const auto& p : model.mesh.materials) {
        if (p.count && p.color[3] > 0) {
            auto* tex = p.texture < 0 ? nullptr : model.textures[p.texture].Get();
            const auto op = tex ? D3DTOP_MODULATE : D3DTOP_SELECTARG1;
            d->SetTexture(0, tex), d->SetRenderState(D3DRS_CULLMODE, p.double_sided ? D3DCULL_NONE : D3DCULL_CCW);
            d->SetRenderState(D3DRS_TEXTUREFACTOR, D3DCOLOR_COLORVALUE(p.color[0], p.color[1], p.color[2], p.color[3]));
            d->SetTextureStageState(0, D3DTSS_COLOROP, op), d->SetTextureStageState(0, D3DTSS_ALPHAOP, op);
            if (FAILED(d->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, model.vertex_count, off, p.count / 3)))
                return false;
        }
        off += p.count;
    } return true)
FN(
    bool render_image(IDirect3DDevice9* d, const ImageModel& model, const float* m, Placement pl), D3DVIEWPORT9 vp{};
    D3DSURFACE_DESC desc{}; ComPtr<IDirect3DSurface9> rt;
    if (!model.texture || FAILED(d->GetViewport(&vp)) || !vp.Width || !vp.Height ||
        FAILED(d->GetRenderTarget(0, &rt)) || FAILED(rt->GetDesc(&desc)) ||
        uint64_t(desc.Width) * desc.Height > 4096u * 4096u || desc.MultiSampleType != D3DMULTISAMPLE_NONE) return false;
    InternalCall bypass;
    if (FAILED(!pmx_state ? d->CreateStateBlock(D3DSBT_ALL, &pmx_state) : pmx_state->Capture())) return false;
    struct Guard{FN(~Guard(), WHEN(pmx_state, SUCCEEDED(pmx_state->Apply())))} guard; d->SetVertexShader(nullptr);
    d->SetPixelShader(nullptr); d->SetFVF(D3DFVF_XYZ | D3DFVF_TEX1);
    static constexpr DWORD rs[]{D3DRS_ZENABLE,
                                0,
                                D3DRS_ZWRITEENABLE,
                                0,
                                D3DRS_LIGHTING,
                                0,
                                D3DRS_STENCILENABLE,
                                0,
                                D3DRS_FOGENABLE,
                                0,
                                D3DRS_CULLMODE,
                                D3DCULL_NONE,
                                D3DRS_COLORWRITEENABLE,
                                15,
                                D3DRS_ALPHATESTENABLE,
                                0,
                                D3DRS_ALPHABLENDENABLE,
                                1,
                                D3DRS_BLENDOP,
                                D3DBLENDOP_ADD,
                                D3DRS_SRCBLEND,
                                D3DBLEND_SRCALPHA,
                                D3DRS_DESTBLEND,
                                D3DBLEND_INVSRCALPHA,
                                D3DRS_SEPARATEALPHABLENDENABLE,
                                1,
                                D3DRS_BLENDOPALPHA,
                                D3DBLENDOP_ADD,
                                D3DRS_SRCBLENDALPHA,
                                D3DBLEND_ONE,
                                D3DRS_DESTBLENDALPHA,
                                D3DBLEND_INVSRCALPHA};
    for (size_t i = 0; i < std::size(rs); i += 2) d->SetRenderState(D3DRENDERSTATETYPE(rs[i]), rs[i + 1]);
    static constexpr DWORD ss[]{D3DSAMP_MAGFILTER, D3DTEXF_LINEAR, D3DSAMP_MINFILTER, D3DTEXF_LINEAR, D3DSAMP_MIPFILTER,
                                D3DTEXF_NONE, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP};
    for (size_t i = 0; i < std::size(ss); i += 2) d->SetSamplerState(0, D3DSAMPLERSTATETYPE(ss[i]), ss[i + 1]);
    static constexpr DWORD tss[]{D3DTSS_TEXCOORDINDEX, 0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE, D3DTSS_COLOROP,
                                 D3DTOP_SELECTARG1, D3DTSS_COLORARG1, D3DTA_TEXTURE, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1,
                                 D3DTSS_ALPHAARG1, D3DTA_TEXTURE};
    for (size_t i = 0; i < std::size(tss); i += 2)
        d->SetTextureStageState(0, D3DTEXTURESTAGESTATETYPE(tss[i]), tss[i + 1]);
    d->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    d->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE); D3DMATRIX id{}, proj{};
    id._11 = id._22 = id._33 = id._44 = 1; proj = id;
    const PmxFrame frm(model.half_width, model.half_height, m[0], m[5], m[12], m[13]); proj._11 = frm.sx;
    proj._22 = frm.sy; proj._41 = frm.x; proj._42 = frm.y; pl.apply(&proj._11); proj._33 = .25f; proj._43 = .5f;
    d->SetTransform(D3DTS_WORLD, &id); d->SetTransform(D3DTS_VIEW, &id); d->SetTransform(D3DTS_PROJECTION, &proj);
    d->SetTexture(0, model.texture.Get()); struct QuadVertex { float x, y, z, u, v; };
    const float hw = model.half_width, hh = model.half_height; const QuadVertex quad[]{
        {-hw, hh, 0.f, 0.f, 0.f}, {hw, hh, 0.f, 1.f, 0.f}, {-hw, -hh, 0.f, 0.f, 1.f}, {hw, -hh, 0.f, 1.f, 1.f}};
    return SUCCEEDED(d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(QuadVertex))))

void*(__fastcall* original_load)(void*, unsigned*);
void*(__fastcall* original_create)(void*, const char*);
intptr_t(__fastcall* original_draw)(uint8_t*, const uint8_t*);
constexpr std::string_view folders[]{"000_rio", "001_kyoka", "002_gen"};
constexpr size_t slots = std::size(folders);
struct Package {
    std::map<std::string, Bytes, std::less<>> files;
    bool failed = false;
} packages[slots];
std::atomic_bool replaced[slots]{};
bool auto_fit = false;
std::mutex packages_mutex, models_mutex;
struct Instance {
    const void* model{};
    size_t slot{};
    Kind kind{};
    Framing fit{};
};
std::array<Instance, slots * 8> models{};

FN(size_t slot_for(std::string_view& path), if (!path.starts_with("/data/product/live2d/")) return slots;
   path.remove_prefix(21); const auto sl = path.find('/');
   for (size_t i = 0; sl != path.npos && i < slots;
        ++i) if (path.substr(0, sl) == folders[i]) return path.remove_prefix(sl + 1),
   i;
   return slots)
FN(JsonObject parse_json(std::string_view s), WHEN(s.starts_with("\xef\xbb\xbf"), s.remove_prefix(3));
   return JsonObject::Parse(winrt::to_hstring(s)))
FN(
    Package prepare(const fs::path& path, std::string_view native),
    struct Apt {
        HRESULT hr = RoInitialize(RO_INIT_MULTITHREADED);
        FN(~Apt(), WHEN(SUCCEEDED(hr), RoUninitialize()))
    } apt;
    auto as_sv = [](const Bytes& b) { return std::string_view(reinterpret_cast<const char*>(b.data()), b.size()); };
    auto source = parse_json(as_sv(read_file(path, 4 << 20)));
    WHEN(source.GetNamedNumber(L"Version") != 3, throw std::runtime_error("expected Cubism model3"));
    auto src = source.GetNamedObject(L"FileReferences"), manifest = parse_json(native),
    refs = manifest.GetNamedObject(L"FileReferences");
    Package res; size_t rem = 192 << 20;
    auto load_asset = [&](const winrt::hstring& ref, const std::string& alias) -> Bytes& {
        auto& d = res.files[alias];
        return d = read_file(asset(path.parent_path(), ref.c_str()), rem), rem -= d.size(), d;
    };
    auto& moc = load_asset(src.GetNamedString(L"Moc"), "gd.moc3");
    auto check = reinterpret_cast<int(__fastcall*)(void*, unsigned)>(at(target::get().moc_check.address));
    WHEN(moc.size() < 1920 || memcmp(moc.data(), "MOC3", 4) || !moc[4] || moc[4] > 5 || moc[5] != 0 ||
             !check(moc.data(), unsigned(moc.size())),
         throw std::runtime_error("invalid or unsupported MOC3"));
    refs.SetNamedValue(L"Moc", JsonValue::CreateStringValue(L"gd.moc3")); auto texs = src.GetNamedArray(L"Textures");
    WHEN(!texs.Size() || texs.Size() > 16, throw std::runtime_error("invalid texture count")); JsonArray aliases;
    TextureBudget budget; for (unsigned i = 0; i < texs.Size(); ++i) {
        const auto nm = "gd" + std::to_string(i) + ".png";
        auto& png = load_asset(texs.GetStringAt(i), nm);
        rem += png.size(), budget.prepare_png(png);
        WHEN(png.size() > rem, throw std::runtime_error("package too large"));
        rem -= png.size(), aliases.Append(JsonValue::CreateStringValue(winrt::to_hstring(nm)));
    } refs.SetNamedValue(L"Textures", aliases);
    src.HasKey(L"Physics") ? (parse_json(as_sv(load_asset(src.GetNamedString(L"Physics"), "gd.physics3.json"))),
                              refs.SetNamedValue(L"Physics", JsonValue::CreateStringValue(L"gd.physics3.json")), void())
                           : WHEN(refs.HasKey(L"Physics"), refs.Remove(L"Physics"));
    for (auto k : {L"Groups", L"HitAreas", L"Layout"})
        WHEN(source.HasKey(k), manifest.SetNamedValue(k, source.GetNamedValue(k)));
    auto json = winrt::to_string(manifest.Stringify()); res.files["manifest"] = Bytes(json.begin(), json.end());
    return res)
FN(void* copy_buffer(const Bytes& d, unsigned* sz), auto* mem = reinterpret_cast<uint8_t*(__fastcall*)(size_t, size_t)>(
                                                        at(target::get().game_alloc.address))(d.size() + 1, 64);
   WHEN(mem, (memcpy(mem, d.data(), d.size()), mem[d.size()] = 0, *sz = unsigned(d.size()))); return mem)
HK(
    load, (void* name, unsigned* size)->void*, auto* w = static_cast<const uintptr_t*>(name);
    std::string_view path(w[3] < 16 ? static_cast<const char*>(name) : reinterpret_cast<const char*>(w[0]), w[2]);
    const size_t slot = slot_for(path); const bool mf = path.ends_with(".model3.json");
    if (slot == slots || config.characters[slot].empty() ||
        (!mf && !path.starts_with("gd"))) return original_load(name, size);
    if (!mf) {
        std::lock_guard lk(packages_mutex);
        const auto& files = packages[slot].files;
        auto it = files.find(path);
        if (it == files.end())
            return original_load(name, size);
        auto* mem = copy_buffer(it->second, size);
        WHEN(mem && path == "gd.moc3", replaced[slot] = true);
        reinterpret_cast<void(__fastcall*)(void*)>(at(target::get().game_string_free.address))(name);
        return mem;
    } void* nat = original_load(name, size);
    if (!nat || !*size) return nat; std::lock_guard lk(packages_mutex); auto& pkg = packages[slot];
    if (pkg.failed) return nat; try {
        if (kind(config.characters[slot]) != Kind::Live2D)
            return nat;
        WHEN(pkg.files.empty(),
             (log("Characters: %ls preparing Live2D package", names[slot]),
              pkg = prepare(config.characters[slot], {static_cast<const char*>(nat), *size}),
              log("Characters: %ls Live2D package ready (%zu files)", names[slot], pkg.files.size())));
        if (auto* mem = copy_buffer(pkg.files.at("manifest"), size))
            return reinterpret_cast<void(__fastcall*)(void*)>(at(target::get().cubism_release.address))(nat), mem;
    } catch (const std::exception& e) {
        pkg.failed = true, log("Characters: %ls Live2D error (%s), using original", names[slot], e.what());
    } catch (...) {
        pkg.failed = true, log("Characters: %ls Live2D package invalid or incomplete, using original", names[slot]);
    } return nat);
HK(
    create, (void* mgr, const char* file)->void*, std::string_view path = file ? file : "";
    const size_t slot = slot_for(path); void* model = original_create(mgr, file); if (model) {
        std::lock_guard lk(models_mutex);
        for (auto& e : models)
            WHEN(e.model == model, e = {});
        try {
            const auto t = slot < slots ? kind(config.characters[slot]) : Kind::Original;
            WHEN(t == Kind::Pmx || t == Kind::Image ||
                     (t == Kind::Live2D && (auto_fit || config.placement[slot].changed())),
                 (std::move_backward(models.begin(), models.end() - 1, models.end()), models.front() = {model, slot, t},
                  WHEN(t == Kind::Pmx, log("Characters: %ls PMX attached", names[slot])),
                  WHEN(t == Kind::Image, log("Characters: %ls image attached", names[slot]))));
        } catch (...) {
        }
    } return model);
template <class T>
FN(T drawable(const target::Site& s, void* core), return reinterpret_cast<T(__fastcall*)(void*)>(at(s.address))(core))
FN(void measure(Instance& inst, const uint8_t* model, const float* view),
   const auto* fw = *reinterpret_cast<const uint8_t* const*>(model + L::loaded),
   *base = *reinterpret_cast<const uint8_t* const*>(model + L::model_matrix);
   void* core = fw ? *reinterpret_cast<void* const*>(fw + L::core_model) : nullptr; if (!fw || !base || !core) return;
   const auto& p = target::get();
   Drawables geom{drawable<int>(p.drawable_count, core), drawable<const uint8_t*>(p.drawable_flags, core),
                  drawable<const float*>(p.drawable_opacity, core), drawable<const int*>(p.drawable_sizes, core),
                  drawable<const float* const*>(p.drawable_xy, core)};
   WHEN(inst.fit.measure(geom, reinterpret_cast<const float*>(base + L::matrix), view),
        log("Characters: %ls Live2D fit scale %.3f offset %.3f %.3f", names[inst.slot], inst.fit.scale, inst.fit.x,
            inst.fit.y)))
    HK(
        draw, (uint8_t* model, const uint8_t* matrix)->intptr_t, profile::Scope span{"Character draw"};
        if (!model || !matrix || !*reinterpret_cast<void**>(model + L::loaded) || !model[L::visible] ||
            model[L::hidden]) return original_draw(model, matrix);
        const auto* view = reinterpret_cast<const float*>(matrix + L::matrix); Instance sel{}; {
            std::lock_guard lk(models_mutex);
            for (auto& e : models)
                if (e.model == model) {
                    WHEN(auto_fit && e.kind == Kind::Live2D && !e.fit.ready && replaced[e.slot],
                         measure(e, model, view));
                    sel = e;
                    break;
                }
        } if (sel.kind == Kind::Pmx && draw_pmx(sel.slot, view)) return 0;
        if (sel.kind == Kind::Image && draw_image(sel.slot, view)) return 0;
        if (sel.kind == Kind::Live2D && replaced[sel.slot] && (sel.fit.ready || config.placement[sel.slot].changed())) {
            struct {
                uintptr_t vtable;
                float data[16];
            } adj;
            memcpy(&adj, matrix, sizeof(adj));
            WHEN(sel.fit.ready, sel.fit.apply(adj.data)), config.placement[sel.slot].apply(adj.data);
            return original_draw(model, reinterpret_cast<const uint8_t*>(&adj));
        } return original_draw(model, matrix));
FN(bool matches(const target::Site& s),
   return s.address && s.signature.length && !memcmp(at(s.address), s.signature.storage.data(), s.signature.length))
} // namespace

FN(void reset(), pmx_depth.Reset(); pmx_state.Reset(); for (auto& m : pmx_models) m = {};
   for (auto& m : image_models) m = {})
FN(
    bool draw_pmx(size_t slot, const float* proj), auto& m = pmx_models[slot]; auto* d = device();
    if (!d || m.failed) return false; try {
        const bool first = !m.vertices;
        WHEN(first, (log("Characters: %ls preparing PMX", names[slot]), m.load(d, config.characters[slot])));
        if (render_pmx(d, m, proj, config.placement[slot]))
            return WHEN(first, log("Characters: %ls PMX rendered (%u vertices, projection %.2f %.2f %.2f %.2f)",
                                   names[slot], m.vertex_count, proj[0], proj[5], proj[12], proj[13])),
                   true;
    } catch (const std::exception& e) { log("Characters: %ls PMX error (%s)", names[slot], e.what()); } catch (...) {
    } m = {};
    m.failed = true; pmx_depth.Reset(); pmx_state.Reset();
    log("Characters: %ls PMX load or draw failed, using original", names[slot]); return false)
FN(
    bool draw_image(size_t slot, const float* proj), auto& m = image_models[slot]; auto* d = device();
    if (!d || m.failed) return false; try {
        const bool first = !m.texture;
        WHEN(first, (log("Characters: %ls preparing image", names[slot]), m.load(d, config.characters[slot])));
        if (render_image(d, m, proj, config.placement[slot]))
            return WHEN(first, log("Characters: %ls image rendered (%ux%u, projection %.2f %.2f %.2f %.2f)",
                                   names[slot], m.width, m.height, proj[0], proj[5], proj[12], proj[13])),
                   true;
    } catch (const winrt::hresult_error& e) {
        log("Characters: %ls image error (%08lx)", names[slot], long(e.code()));
    } catch (const std::exception& e) { log("Characters: %ls image error (%s)", names[slot], e.what()); } catch (...) {
    } m = {};
    m.failed = true; pmx_state.Reset(); log("Characters: %ls image load or draw failed, using original", names[slot]);
    return false)
FN(
    void configure(const target::Profile& p, std::vector<DiagnosticHook>& hooks), bool live = false, pmx = false,
    img = false;
    for (const auto& path : config.characters) live |= kind(path) == Kind::Live2D, pmx |= kind(path) == Kind::Pmx,
    img |= kind(path) == Kind::Image;
    auto hk =
        [&](const target::Site& s, auto* fn, auto** orig) {
            hooks.push_back(bind_hook(s, reinterpret_cast<void*>(fn), reinterpret_cast<void**>(orig)));
        };
    WHEN(live, (matches(p.cubism_read) && matches(p.cubism_release) && matches(p.game_alloc) &&
                matches(p.game_string_free) && matches(p.moc_check))
                   ? hk(p.cubism_read, load, &original_load)
                   : log("Characters: Live2D disabled, loader signature mismatch"));
    auto_fit = live && config.live2d_auto_fit && matches(p.drawable_count) && matches(p.drawable_flags) &&
               matches(p.drawable_opacity) && matches(p.drawable_sizes) && matches(p.drawable_xy);
    WHEN(live && config.live2d_auto_fit && !auto_fit, log("Characters: Auto Fit disabled, Cubism signature mismatch"));
    WHEN(pmx || img || auto_fit ||
             (live &&
              std::any_of(config.placement.begin(), config.placement.end(), [](auto v) { return v.changed(); })),
         (matches(p.cubism_model) && matches(p.cubism_draw))
             ? (hk(p.cubism_model, create, &original_create), hk(p.cubism_draw, draw, &original_draw))
             : log("Characters: PMX, image, and character framing disabled, renderer signature mismatch")))
} // namespace characters
} // namespace gd
#undef HK
#undef FN
#undef WHEN
