#include "notes.h"
#include "characters.h"
#include "inline_hook.h"
#include "webp_image.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <limits>
#include <mutex>
#include <objbase.h>
#include <propidl.h>
#include <stdexcept>
#include <string>
#include <wincodec.h>
#include <winrt/base.h>
#include <wrl/client.h>

namespace gd::notes {
namespace {
using Microsoft::WRL::ComPtr;
using winrt::check_hresult;

constexpr size_t kMaxFileBytes = 64u << 20;
constexpr size_t kMaxFrames = 256;
constexpr size_t kMaxTotalPixelBytes = 128u << 20;
constexpr unsigned kMaxCanvasDim = 8192;
constexpr uint64_t kMaxCanvasPixels = 16ULL << 20;

struct NativeRegion {
    uint16_t handle;
    uint16_t pad[3];
    float width;
    float height;
    float half_width;
    float half_height;
    float u0;
    float v0;
    float u1;
    float v1;
};
static_assert(sizeof(NativeRegion) == target::layout::region_stride);

struct ComScope {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool balance = false;
    ComScope() {
        if (hr == S_OK || hr == S_FALSE)
            balance = true;
        else if (hr != RPC_E_CHANGED_MODE)
            check_hresult(hr);
    }
    ~ComScope() noexcept {
        if (balance)
            CoUninitialize();
    }
    ComScope(const ComScope&) = delete;
    ComScope& operator=(const ComScope&) = delete;
};

std::pair<unsigned, unsigned> fit_dimensions(unsigned w, unsigned h, unsigned max_dim) noexcept {
    if (w <= max_dim && h <= max_dim)
        return {w, h};
    if (w >= h) {
        const unsigned dh = std::max(1u, static_cast<unsigned>((uint64_t(h) * max_dim + w / 2) / w));
        return {max_dim, std::min(max_dim, dh)};
    }
    const unsigned dw = std::max(1u, static_cast<unsigned>((uint64_t(w) * max_dim + h / 2) / h));
    return {std::min(max_dim, dw), max_dim};
}

void validate_canvas_dimensions(unsigned w, unsigned h) {
    if (!w || !h || w > kMaxCanvasDim || h > kMaxCanvasDim || uint64_t(w) * h > kMaxCanvasPixels)
        throw std::runtime_error("unsupported note image dimensions");
}

std::vector<uint8_t> copy_bgra_source(IWICImagingFactory* fac, IWICBitmapSource* src, unsigned w, unsigned h) {
    ComPtr<IWICBitmapSource> cur = src;
    WICPixelFormatGUID pf{};
    check_hresult(cur->GetPixelFormat(&pf));
    if (pf != GUID_WICPixelFormat32bppBGRA) {
        ComPtr<IWICFormatConverter> conv;
        check_hresult(fac->CreateFormatConverter(&conv));
        check_hresult(conv->Initialize(cur.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                       WICBitmapPaletteTypeCustom));
        cur = conv;
    }
    std::vector<uint8_t> out(size_t(w) * h * 4);
    check_hresult(cur->CopyPixels(nullptr, w * 4, static_cast<UINT>(out.size()), out.data()));
    return out;
}

std::vector<uint8_t> snapshot_canvas(IWICImagingFactory* fac, const std::vector<uint8_t>& canvas, unsigned cw,
                                     unsigned ch, unsigned out_w, unsigned out_h) {
    if (cw == out_w && ch == out_h)
        return canvas;
    ComPtr<IWICBitmap> bmp;
    ComPtr<IWICBitmapScaler> scaler;
    check_hresult(fac->CreateBitmapFromMemory(cw, ch, GUID_WICPixelFormat32bppBGRA, cw * 4,
                                              static_cast<UINT>(canvas.size()), const_cast<BYTE*>(canvas.data()),
                                              &bmp));
    check_hresult(fac->CreateBitmapScaler(&scaler));
    check_hresult(scaler->Initialize(bmp.Get(), out_w, out_h, WICBitmapInterpolationModeFant));
    return copy_bgra_source(fac, scaler.Get(), out_w, out_h);
}

void composite_bgra(std::vector<uint8_t>& canvas, unsigned cw, unsigned ch, const std::vector<uint8_t>& src,
                    unsigned fw, unsigned fh, unsigned fx, unsigned fy, bool no_blend) noexcept {
    for (unsigned y = 0; y < fh && fy + y < ch; ++y) {
        for (unsigned x = 0; x < fw && fx + x < cw; ++x) {
            const uint8_t* s = src.data() + (size_t(y) * fw + x) * 4;
            uint8_t* d = canvas.data() + (size_t(fy + y) * cw + (fx + x)) * 4;
            const unsigned sa = s[3];
            if (no_blend || sa == 255u) {
                std::memcpy(d, s, 4);
            } else if (sa > 0u) {
                const unsigned da_rem = (unsigned(d[3]) * (255u - sa)) / 255u;
                const unsigned out_a = sa + da_rem;
                if (out_a > 0u) {
                    d[0] = static_cast<uint8_t>((unsigned(s[0]) * sa + unsigned(d[0]) * da_rem) / out_a);
                    d[1] = static_cast<uint8_t>((unsigned(s[1]) * sa + unsigned(d[1]) * da_rem) / out_a);
                    d[2] = static_cast<uint8_t>((unsigned(s[2]) * sa + unsigned(d[2]) * da_rem) / out_a);
                    d[3] = static_cast<uint8_t>(std::min(255u, out_a));
                }
            }
        }
    }
}

void clear_rect(std::vector<uint8_t>& canvas, unsigned cw, unsigned ch, unsigned fx, unsigned fy, unsigned fw,
                unsigned fh) noexcept {
    if (fx >= cw || fy >= ch)
        return;
    const unsigned w = std::min(fw, cw - fx);
    const unsigned h = std::min(fh, ch - fy);
    for (unsigned y = 0; y < h; ++y)
        std::memset(canvas.data() + (size_t(fy + y) * cw + fx) * 4, 0, size_t(w) * 4);
}

DecodedAnimation decode_webp(IWICImagingFactory* fac, std::span<const uint8_t> data, unsigned max_dim) {
    WebPAnimInfo info{};
    auto dec = webp::open_decoder(data, MODE_BGRA, info);
    const unsigned canvas_w = info.canvas_width;
    const unsigned canvas_h = info.canvas_height;
    validate_canvas_dimensions(canvas_w, canvas_h);

    const auto [out_w, out_h] = fit_dimensions(canvas_w, canvas_h, max_dim);
    const size_t raw_frame_bytes = size_t(canvas_w) * canvas_h * 4;
    const size_t out_frame_bytes = size_t(out_w) * out_h * 4;
    if (out_frame_bytes > kMaxTotalPixelBytes)
        throw std::runtime_error("note animation frame exceeds memory budget");

    DecodedAnimation anim{out_w, out_h, {}};
    size_t used_bytes = 0;
    int prev_ts = 0;

    while (WebPAnimDecoderHasMoreFrames(dec.get()) && anim.frames.size() < kMaxFrames) {
        if (used_bytes + out_frame_bytes > kMaxTotalPixelBytes)
            break;
        uint8_t* buf = nullptr;
        int ts = 0;
        if (!WebPAnimDecoderGetNext(dec.get(), &buf, &ts) || !buf)
            throw std::runtime_error("failed to decode WebP frame");
        const unsigned raw_dur = ts > prev_ts ? static_cast<unsigned>(ts - prev_ts) : 0u;
        prev_ts = ts;
        const unsigned duration_ms = raw_dur == 0 ? 100u : std::max(10u, raw_dur);

        if (canvas_w == out_w && canvas_h == out_h) {
            anim.frames.push_back({duration_ms, std::vector<uint8_t>(buf, buf + raw_frame_bytes)});
        } else {
            ComPtr<IWICBitmap> bmp;
            ComPtr<IWICBitmapScaler> scaler;
            check_hresult(fac->CreateBitmapFromMemory(canvas_w, canvas_h, GUID_WICPixelFormat32bppBGRA, canvas_w * 4,
                                                      static_cast<UINT>(raw_frame_bytes), buf, &bmp));
            check_hresult(fac->CreateBitmapScaler(&scaler));
            check_hresult(scaler->Initialize(bmp.Get(), out_w, out_h, WICBitmapInterpolationModeFant));
            anim.frames.push_back({duration_ms, copy_bgra_source(fac, scaler.Get(), out_w, out_h)});
        }
        used_bytes += out_frame_bytes;
    }
    if (anim.frames.empty())
        throw std::runtime_error("WebP contained no frames");
    return anim;
}

bool read_meta_uint(IWICMetadataQueryReader* r, const wchar_t* name, unsigned& out) noexcept {
    if (!r)
        return false;
    PROPVARIANT pv{};
    PropVariantInit(&pv);
    bool ok = false;
    if (SUCCEEDED(r->GetMetadataByName(name, &pv))) {
        if (pv.vt == VT_UI2) {
            out = pv.uiVal;
            ok = true;
        } else if (pv.vt == VT_UI1) {
            out = pv.bVal;
            ok = true;
        } else if (pv.vt == VT_UI4) {
            out = pv.ulVal;
            ok = true;
        }
    }
    PropVariantClear(&pv);
    return ok;
}

DecodedAnimation decode_animated_gif(IWICImagingFactory* fac, IWICBitmapDecoder* dec, UINT frame_count,
                                     unsigned max_dim) {
    ComPtr<IWICBitmapFrameDecode> first;
    check_hresult(dec->GetFrame(0, &first));
    UINT f0_w = 0, f0_h = 0;
    check_hresult(first->GetSize(&f0_w, &f0_h));
    unsigned canvas_w = f0_w, canvas_h = f0_h;

    ComPtr<IWICMetadataQueryReader> gmeta;
    if (SUCCEEDED(dec->GetMetadataQueryReader(&gmeta)) && gmeta) {
        unsigned lw = 0, lh = 0;
        if (read_meta_uint(gmeta.Get(), L"/logscrdesc/Width", lw) && lw > 0)
            canvas_w = lw;
        if (read_meta_uint(gmeta.Get(), L"/logscrdesc/Height", lh) && lh > 0)
            canvas_h = lh;
    }
    validate_canvas_dimensions(canvas_w, canvas_h);

    const auto [out_w, out_h] = fit_dimensions(canvas_w, canvas_h, max_dim);
    const size_t out_frame_bytes = size_t(out_w) * out_h * 4;
    if (out_frame_bytes > kMaxTotalPixelBytes)
        throw std::runtime_error("note animation frame exceeds memory budget");

    DecodedAnimation anim{out_w, out_h, {}};
    std::vector<uint8_t> canvas(size_t(canvas_w) * canvas_h * 4, 0);
    std::vector<uint8_t> prev_canvas;
    size_t used_bytes = 0;

    for (UINT i = 0; i < frame_count && anim.frames.size() < kMaxFrames; ++i) {
        if (used_bytes + out_frame_bytes > kMaxTotalPixelBytes)
            break;
        ComPtr<IWICBitmapFrameDecode> frm;
        check_hresult(dec->GetFrame(i, &frm));
        UINT fw = 0, fh = 0;
        check_hresult(frm->GetSize(&fw, &fh));
        validate_canvas_dimensions(fw, fh);

        unsigned left = 0, top = 0, mw = fw, mh = fh, delay = 0, disposal = 0;
        unsigned duration_ms = 100;
        ComPtr<IWICMetadataQueryReader> fmeta;
        if (SUCCEEDED(frm->GetMetadataQueryReader(&fmeta)) && fmeta) {
            read_meta_uint(fmeta.Get(), L"/imgdesc/Left", left);
            read_meta_uint(fmeta.Get(), L"/imgdesc/Top", top);
            read_meta_uint(fmeta.Get(), L"/imgdesc/Width", mw);
            read_meta_uint(fmeta.Get(), L"/imgdesc/Height", mh);
            if (read_meta_uint(fmeta.Get(), L"/grctlext/Delay", delay)) {
                duration_ms = delay * 10u;
                if (duration_ms < 20u)
                    duration_ms = 100u;
            }
            read_meta_uint(fmeta.Get(), L"/grctlext/Disposal", disposal);
        }

        if (disposal == 3u)
            prev_canvas = canvas;

        const auto frame_bgra = copy_bgra_source(fac, frm.Get(), fw, fh);
        composite_bgra(canvas, canvas_w, canvas_h, frame_bgra, fw, fh, left, top, false);
        anim.frames.push_back({duration_ms, snapshot_canvas(fac, canvas, canvas_w, canvas_h, out_w, out_h)});
        used_bytes += out_frame_bytes;

        if (disposal == 2u)
            clear_rect(canvas, canvas_w, canvas_h, left, top, mw ? mw : fw, mh ? mh : fh);
        else if (disposal == 3u && !prev_canvas.empty())
            canvas = prev_canvas;
    }
    if (anim.frames.empty())
        throw std::runtime_error("animated GIF contained no frames");
    return anim;
}

DecodedAnimation decode_static_image(IWICImagingFactory* fac, IWICBitmapDecoder* dec, unsigned max_dim) {
    ComPtr<IWICBitmapFrameDecode> frm;
    check_hresult(dec->GetFrame(0, &frm));
    UINT w = 0, h = 0;
    check_hresult(frm->GetSize(&w, &h));
    if (!w || !h || w > 16384 || h > 16384 || uint64_t(w) * h > (64ULL << 20))
        throw std::runtime_error("unsupported static note image dimensions");

    const auto [out_w, out_h] = fit_dimensions(w, h, max_dim);
    ComPtr<IWICBitmapSource> src = frm;
    if (out_w != w || out_h != h) {
        ComPtr<IWICBitmapScaler> scaler;
        check_hresult(fac->CreateBitmapScaler(&scaler));
        check_hresult(scaler->Initialize(src.Get(), out_w, out_h, WICBitmapInterpolationModeFant));
        src = scaler;
    }
    DecodedAnimation anim{out_w, out_h, {}};
    anim.frames.push_back({100u, copy_bgra_source(fac, src.Get(), out_w, out_h)});
    return anim;
}

struct LaneAsset {
    std::wstring loaded_path;
    DecodedAnimation anim;
    AnimationTimeline timeline;
    std::vector<ComPtr<IDirect3DTexture9>> textures;
    bool decoded = false;
    bool decode_failed = false;
    bool upload_failed = false;

    void release_gpu() noexcept {
        textures.clear();
        upload_failed = false;
    }

    bool ensure_decoded(const std::wstring& path, const wchar_t* label) noexcept {
        if (path.empty())
            return false;
        if (loaded_path != path) {
            *this = {};
            loaded_path = path;
        }
        if (decode_failed)
            return false;
        if (!decoded) {
            try {
                if (kind(path) != Kind::Image)
                    throw std::runtime_error("invalid note image path");
                anim = decode_animation_file(path, 1024);
                if (!anim.width || !anim.height || anim.frames.empty())
                    throw std::runtime_error("empty decoded note image");
                timeline.build(anim.frames);
                decoded = true;
            } catch (const winrt::hresult_error& e) {
                decode_failed = true;
                log("Notes: %ls decode error (%08lx), keeping original", label, static_cast<long>(e.code()));
                return false;
            } catch (const std::exception& e) {
                decode_failed = true;
                log("Notes: %ls decode error (%s), keeping original", label, e.what());
                return false;
            } catch (...) {
                decode_failed = true;
                log("Notes: %ls decode failed, keeping original", label);
                return false;
            }
        }
        return true;
    }

    IDirect3DTexture9* texture_at(const std::wstring& path, const wchar_t* label, double elapsed_seconds,
                                  IDirect3DDevice9* dev_override = nullptr) noexcept {
        auto* dev = dev_override ? dev_override : characters::device();
        if (!dev || !ensure_decoded(path, label) || upload_failed)
            return nullptr;

        if (textures.empty()) {
            ComPtr<IDirect3DTexture9> staging;
            HRESULT hr = dev->CreateTexture(anim.width, anim.height, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &staging,
                                            nullptr);
            if (FAILED(hr)) {
                upload_failed = true;
                log("Notes: %ls staging texture creation failed (%08lx), keeping original", label, hr);
                return nullptr;
            }
            textures.reserve(anim.frames.size());
            const size_t stride = size_t(anim.width) * 4;
            for (const auto& f : anim.frames) {
                D3DLOCKED_RECT locked{};
                if (f.bgra.size() != stride * anim.height || FAILED(hr = staging->LockRect(0, &locked, nullptr, 0))) {
                    textures.clear();
                    upload_failed = true;
                    log("Notes: %ls staging lock failed (%08lx), keeping original", label, hr);
                    return nullptr;
                }
                for (unsigned y = 0; y < anim.height; ++y)
                    std::memcpy(static_cast<uint8_t*>(locked.pBits) + size_t(y) * locked.Pitch,
                                f.bgra.data() + size_t(y) * stride, stride);
                staging->UnlockRect(0);

                ComPtr<IDirect3DTexture9> gpu;
                if (FAILED(hr = dev->CreateTexture(anim.width, anim.height, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT,
                                                   &gpu, nullptr)) ||
                    FAILED(hr = dev->UpdateTexture(staging.Get(), gpu.Get()))) {
                    textures.clear();
                    upload_failed = true;
                    log("Notes: %ls GPU texture upload failed (%08lx), keeping original", label, hr);
                    return nullptr;
                }
                textures.push_back(std::move(gpu));
            }
            log("Notes: %ls ready (%ux%u, %zu frame%s)", label, anim.width, anim.height, textures.size(),
                textures.size() == 1 ? "" : "s");
        }

        const size_t idx = timeline.frame_at(elapsed_seconds);
        return idx < textures.size() ? textures[idx].Get() : textures[0].Get();
    }

    IDirect3DTexture9* current_texture(const std::wstring& path, const wchar_t* label) noexcept {
        return texture_at(path, label, seconds());
    }
};

std::array<LaneAsset, guitar_keys.size()> guitar_assets;
std::array<LaneAsset, drum_keys.size()> drum_assets;
LaneAsset guitar_hit_asset;
LaneAsset drum_hit_asset;
std::mutex hit_effect_mutex;
std::atomic<int> active_3d_instrument{0};

enum class HitLeafKind : uint8_t { BurstPrimary = 0, BurstSecondary = 1, Hold = 2 };
struct HitLeafSlot {
    uint8_t player = 0;
    uint8_t lane = 0;
    uint8_t sub = 0;
    HitLeafKind kind = HitLeafKind::BurstPrimary;
};
FlatMap<const uint8_t*, HitLeafSlot> hit_leaf_cache;
std::array<const uint8_t*, 6> hit_leaf_stamp{};

bool guitar_ready = false;
bool drum_ready = false;

thread_local int active_gf_player = -1;
thread_local int active_gf_lane = -1;
thread_local int active_dm_lane = -1;
thread_local int active_dm_icon_mode = -1;
thread_local IDirect3DBaseTexture9* active_target_tex = nullptr;
thread_local IDirect3DTexture9* active_replacement_tex = nullptr;

using DmNoteDrawFn = void(__fastcall*)(float, float, int, uint8_t, float);
using DmNoteIconsDrawFn = uintptr_t(__fastcall*)(uintptr_t, int, int, int);
using DmNoteIconDrawFn = void(__fastcall*)(int, int, float, float, int);
using NoteQuad2DFn = void(__fastcall*)(const NativeRegion*, float, float, float, float, uint8_t, uint8_t, uint8_t,
                                       uint8_t);
DmNoteDrawFn original_dm_note_draw = nullptr;
DmNoteIconsDrawFn original_dm_note_icons_draw = nullptr;
DmNoteIconDrawFn original_dm_note_icon_draw = nullptr;
NoteQuad2DFn original_note_quad_2d = nullptr;

bool matches(const target::Site& s) noexcept {
    return s.address && s.signature.length &&
           std::memcmp(at(s.address), s.signature.storage.data(), s.signature.length) == 0;
}

void __fastcall hook_dm_note_draw(float x, float y, int sprite_idx, uint8_t alpha, float scale_y) {
    struct DmScope {
        int prev;
        ~DmScope() noexcept {
            active_dm_lane = prev;
        }
    } scope{active_dm_lane};
    active_dm_lane = dm_lane_for_sprite(sprite_idx);
    original_dm_note_draw(x, y, sprite_idx, alpha, scale_y);
}

uintptr_t __fastcall hook_dm_note_icons_draw(uintptr_t ctx, int chart_time, int layout, int mode) {
    struct IconModeScope {
        int prev;
        ~IconModeScope() noexcept {
            active_dm_icon_mode = prev;
        }
    } scope{active_dm_icon_mode};
    active_dm_icon_mode = mode;
    return original_dm_note_icons_draw(ctx, chart_time, layout, mode);
}

void __fastcall hook_dm_note_icon_draw(int lane, int layout, float x, float y, int a5) {
    if (drum_ready && active_dm_icon_mode > 0 && lane >= 0 && static_cast<size_t>(lane) < drum_keys.size()) {
        const auto idx = static_cast<size_t>(lane);
        if (!config.notes.drum[idx].empty() &&
            drum_assets[idx].current_texture(config.notes.drum[idx], drum_keys[idx])) {
            return;
        }
    }
    original_dm_note_icon_draw(lane, layout, x, y, a5);
}

void __fastcall hook_note_quad_2d(const NativeRegion* region, float x, float y, float sx, float sy, uint8_t r,
                                  uint8_t g, uint8_t b, uint8_t a) {
    if (!region) {
        original_note_quad_2d(region, x, y, sx, sy, r, g, b, a);
        return;
    }

    LaneAsset* asset = nullptr;
    const std::wstring* path = nullptr;
    const wchar_t* label = nullptr;
    bool open_note = false;

    if (drum_ready && active_dm_lane >= 0 && static_cast<size_t>(active_dm_lane) < drum_keys.size() &&
        !config.notes.drum[static_cast<size_t>(active_dm_lane)].empty()) {
        const auto idx = static_cast<size_t>(active_dm_lane);
        asset = &drum_assets[idx];
        path = &config.notes.drum[idx];
        label = drum_keys[idx];
    } else if (guitar_ready && active_gf_lane >= 0 && active_gf_lane <= 8 &&
               static_cast<unsigned>(active_gf_player) < 2u) {
        const int slot = gf_lane_for_index(active_gf_lane);
        if (slot >= 0 && !config.notes.guitar[static_cast<size_t>(slot)].empty()) {
            const auto* tbl =
                static_cast<const NativeRegion* const*>(at(target::get().gf_note_regions)) + 83 * active_gf_player;
            const bool is_head = region == tbl[active_gf_lane] || region == tbl[9 + active_gf_lane] ||
                                 region == tbl[51] || region == tbl[52] || region == tbl[53] || region == tbl[54];
            if (is_head) {
                const auto idx = static_cast<size_t>(slot);
                asset = &guitar_assets[idx];
                path = &config.notes.guitar[idx];
                label = guitar_keys[idx];
                open_note = (idx == 5);
            }
        }
    }

    if (asset) {
        if (IDirect3DTexture9* tex = asset->current_texture(*path, label)) {
            const auto& p = target::get();
            flush_sprite_and_invalidate(p);

            NativeRegion custom = *region;
            const auto [qw, qh] =
                compute_quad_size(region->width, region->height, asset->anim.width, asset->anim.height, open_note);
            custom.width = qw;
            custom.height = qh;
            custom.half_width = 0.5f * qw;
            custom.half_height = 0.5f * qh;
            custom.u0 = 0.f;
            custom.v0 = 0.f;
            custom.u1 = 1.f;
            custom.v1 = 1.f;

            struct SubScope {
                ~SubScope() noexcept {
                    active_target_tex = nullptr;
                    active_replacement_tex = nullptr;
                }
            } sub_scope;
            active_target_tex = nullptr;
            active_replacement_tex = tex;
            original_note_quad_2d(&custom, x, y, sx, sy, r, g, b, a);
            flush_sprite_and_invalidate(p);
            return;
        }
    }

    original_note_quad_2d(region, x, y, sx, sy, r, g, b, a);
}

bool is_guitar_cabinet() noexcept {
    if (!target::selected || !gd::game)
        return false;
    const auto& p = target::get();
    return p.cabinet_instrument && memory<uint32_t>(p.cabinet_instrument) == 1;
}

bool hit_effect_spec_for_instrument(bool is_guitar, LaneAsset*& out_asset, const std::wstring*& out_path,
                                    const wchar_t*& out_label) noexcept {
    if (is_guitar) {
        if (!config.guitar_hit_effect_enabled())
            return false;
        out_asset = &guitar_hit_asset;
        out_path = &config.guitar_hit_effect;
        out_label = hit_effect_keys[0];
        return true;
    }
    if (!config.drum_hit_effect_enabled())
        return false;
    out_asset = &drum_hit_asset;
    out_path = &config.drum_hit_effect;
    out_label = hit_effect_keys[1];
    return true;
}

void on_hit_effect_3d_gf(InlineContext& c) noexcept {
    if (c.rcx)
        active_3d_instrument.store(1, std::memory_order_relaxed);
}

void on_hit_effect_3d_dm(InlineContext& c) noexcept {
    if (c.rcx)
        active_3d_instrument.store(2, std::memory_order_relaxed);
}

void refresh_hit_leaf_cache(const uint8_t* const* tbl, size_t lanes) noexcept {
    const std::array<const uint8_t*, 6> stamp{tbl[0], tbl[39], tbl[183], tbl[360], tbl[399], tbl[543]};
    if (stamp == hit_leaf_stamp)
        return;
    hit_leaf_stamp = stamp;
    hit_leaf_cache.clear();
    if (!tbl[0] && !tbl[360])
        return;
    for (uint8_t player = 0; player < 2; ++player) {
        const size_t base = size_t(player) * 360;
        if (!tbl[base])
            continue;
        for (uint8_t lane = 0; lane < lanes; ++lane) {
            for (size_t f = 0; f < 8; ++f) {
                if (const auto* n0 = tbl[base + 39 + size_t(lane) * 16 + f])
                    hit_leaf_cache.emplace(n0, HitLeafSlot{player, lane, 0, HitLeafKind::BurstPrimary});
                if (const auto* n1 = tbl[base + 47 + size_t(lane) * 16 + f])
                    hit_leaf_cache.emplace(n1, HitLeafSlot{player, lane, 0, HitLeafKind::BurstSecondary});
                for (uint8_t sub = 0; sub < 2; ++sub) {
                    if (const auto* n2 = tbl[base + 183 + size_t(lane) * 16 + size_t(sub) * 8 + f])
                        hit_leaf_cache.emplace(n2, HitLeafSlot{player, lane, sub, HitLeafKind::Hold});
                }
            }
        }
    }
}
} // namespace

void AnimationTimeline::build(std::span<const DecodedFrame> frames) {
    cumulative_ms.clear();
    total_ms = 0;
    if (frames.empty())
        return;
    cumulative_ms.reserve(frames.size());
    uint64_t sum = 0;
    constexpr uint64_t kMaxTotal = std::numeric_limits<unsigned>::max();
    for (const auto& f : frames) {
        const unsigned dur = f.duration_ms == 0 ? 100u : std::max(10u, f.duration_ms);
        sum = std::min<uint64_t>(kMaxTotal, sum + dur);
        cumulative_ms.push_back(static_cast<unsigned>(sum));
    }
    total_ms = static_cast<unsigned>(sum);
}

size_t AnimationTimeline::frame_at(double elapsed_seconds) const {
    if (cumulative_ms.size() <= 1 || total_ms == 0 || !std::isfinite(elapsed_seconds) || elapsed_seconds <= 0.0)
        return 0;
    const double ms_f = elapsed_seconds * 1000.0;
    if (!std::isfinite(ms_f) || ms_f <= 0.0)
        return 0;
    const uint64_t t = ms_f < 18446744073709551616.0
                           ? (static_cast<uint64_t>(ms_f) % total_ms)
                           : (static_cast<uint64_t>(std::fmod(ms_f, static_cast<double>(total_ms))) % total_ms);
    const auto it = std::upper_bound(cumulative_ms.begin(), cumulative_ms.end(), static_cast<unsigned>(t));
    return it == cumulative_ms.end() ? (cumulative_ms.size() - 1) : static_cast<size_t>(it - cumulative_ms.begin());
}

std::pair<float, float> compute_quad_size(float orig_w, float orig_h, unsigned img_w, unsigned img_h,
                                          bool open_note) noexcept {
    if (!std::isfinite(orig_w) || !std::isfinite(orig_h) || orig_w <= 0.f || orig_h <= 0.f || !img_w || !img_h)
        return {orig_w, orig_h};
    const float raw_h = orig_w * (static_cast<float>(img_h) / static_cast<float>(img_w));
    const float max_h = open_note ? std::max(orig_h * 4.f, 64.f) : std::max({4.f, orig_h * 4.f, orig_w * 1.5f});
    return {orig_w, std::clamp(raw_h, 4.f, max_h)};
}

DecodedAnimation decode_animation_bytes(std::span<const uint8_t> data, unsigned max_dim) {
    if (data.empty() || data.size() > kMaxFileBytes || !max_dim)
        throw std::runtime_error("invalid note image buffer");

    ComScope com;
    ComPtr<IWICImagingFactory> fac;
    check_hresult(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fac)));

    if (webp::has_riff_magic(data))
        return decode_webp(fac.Get(), data, max_dim);

    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> dec;
    check_hresult(fac->CreateStream(&stream));
    check_hresult(stream->InitializeFromMemory(const_cast<BYTE*>(data.data()), static_cast<DWORD>(data.size())));
    check_hresult(fac->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &dec));

    GUID container{};
    UINT frame_count = 0;
    check_hresult(dec->GetContainerFormat(&container));
    check_hresult(dec->GetFrameCount(&frame_count));
    if (!frame_count)
        throw std::runtime_error("note image contains no frames");

    if (container == GUID_ContainerFormatGif && frame_count > 1)
        return decode_animated_gif(fac.Get(), dec.Get(), frame_count, max_dim);

    return decode_static_image(fac.Get(), dec.Get(), max_dim);
}

DecodedAnimation decode_animation_file(const std::filesystem::path& path, unsigned max_dim) {
    const auto bytes = characters::read_file(path, kMaxFileBytes);
    return decode_animation_bytes(bytes, max_dim);
}

GuitarNoteScope::GuitarNoteScope(int player, int lane) noexcept
    : prev_player(active_gf_player), prev_lane(active_gf_lane) {
    active_gf_player = player;
    active_gf_lane = lane;
}

GuitarNoteScope::~GuitarNoteScope() noexcept {
    active_gf_player = prev_player;
    active_gf_lane = prev_lane;
}

int gf_lane_for_index(int lane) noexcept {
    if (lane >= 0 && lane < 5)
        return lane;
    if (lane >= 5 && lane <= 8)
        return 5;
    return -1;
}

int dm_lane_for_sprite(int sprite_index) noexcept {
    static constexpr int8_t kMap[22]{
        1, 3, 5, 4, 6, 8, 0, 2, 7, // 0..8
        0, 2, 5, 7,                // 9..12
        1, 3, 5, 4, 6, 8, 0, 2, 7  // 13..21
    };
    return (sprite_index >= 0 && sprite_index < 22) ? kMap[sprite_index] : -1;
}

void configure(const target::Profile& p, std::vector<DiagnosticHook>& hooks) {
    guitar_ready = false;
    drum_ready = false;
    if (!config.notes.enabled())
        return;

    if (!matches(p.note_quad_2d) || !matches(p.sprite_batch_flush) || !matches(p.sprite_d3d_flush)) {
        log("Notes: custom notes disabled, sprite quad or batch flush signature mismatch");
        return;
    }

    if (config.notes.guitar_enabled()) {
        if (matches(p.note_draw))
            guitar_ready = true;
        else
            log("Notes: GuitarFreaks custom notes disabled, note_draw signature mismatch");
    }
    bool drum_icons_ready = false;
    if (config.notes.drum_enabled()) {
        if (matches(p.dm_note_draw)) {
            drum_ready = true;
            if (matches(p.dm_note_icons_draw) && matches(p.dm_note_icon_draw))
                drum_icons_ready = true;
            else
                log("Notes: DrumMania native note-icon suppression disabled, signature mismatch");
        } else {
            log("Notes: DrumMania custom notes disabled, dm_note_draw signature mismatch");
        }
    }

    if (!guitar_ready && !drum_ready)
        return;

    hooks.push_back(bind_hook(p.note_quad_2d, reinterpret_cast<void*>(hook_note_quad_2d),
                              reinterpret_cast<void**>(&original_note_quad_2d)));
    if (drum_ready) {
        hooks.push_back(bind_hook(p.dm_note_draw, reinterpret_cast<void*>(hook_dm_note_draw),
                                  reinterpret_cast<void**>(&original_dm_note_draw)));
        if (drum_icons_ready) {
            hooks.push_back(bind_hook(p.dm_note_icons_draw, reinterpret_cast<void*>(hook_dm_note_icons_draw),
                                      reinterpret_cast<void**>(&original_dm_note_icons_draw)));
            hooks.push_back(bind_hook(p.dm_note_icon_draw, reinterpret_cast<void*>(hook_dm_note_icon_draw),
                                      reinterpret_cast<void**>(&original_dm_note_icon_draw)));
        }
    }
}

IDirect3DBaseTexture9* substitute(IDirect3DBaseTexture9* original) {
    return (active_replacement_tex && (!active_target_tex || original == active_target_tex)) ? active_replacement_tex
                                                                                             : original;
}

void reset() {
    active_target_tex = nullptr;
    active_replacement_tex = nullptr;
    for (auto& a : guitar_assets)
        a.release_gpu();
    for (auto& a : drum_assets)
        a.release_gpu();
    std::lock_guard lk(hit_effect_mutex);
    guitar_hit_asset.release_gpu();
    drum_hit_asset.release_gpu();
    active_3d_instrument.store(0, std::memory_order_relaxed);
    hit_leaf_cache.clear();
    hit_leaf_stamp.fill(nullptr);
}

void flush_sprite_and_invalidate(const target::Profile& p) noexcept {
    auto flush_batch = reinterpret_cast<int64_t(__fastcall*)()>(at(p.sprite_batch_flush.address));
    auto flush_d3d = reinterpret_cast<void(__fastcall*)(int64_t, int64_t, int)>(at(p.sprite_d3d_flush.address));
    flush_batch();
    flush_d3d(0, 0, 0);
    if (p.sprite_cached_tex_id)
        memory<uint64_t>(p.sprite_cached_tex_id) = 0;
    if (p.note_batch_tex_id)
        memory<uint32_t>(p.note_batch_tex_id) = 0xFFFFFFFFu;
}

double hit_effect_elapsed_seconds(int age, bool long_effect, unsigned total_ms) noexcept {
    if (total_ms == 0)
        return 0.0;
    const int max_step = long_effect ? 11 : 7;
    const int step = std::clamp(age > 0 ? age - 1 : 0, 0, max_step);
    const double denom = long_effect ? 12.0 : 8.0;
    return (static_cast<double>(step) / denom) * (static_cast<double>(total_ms) / 1000.0);
}

size_t hit_effect_frame_index(const AnimationTimeline& timeline, int age, bool long_effect) noexcept {
    return timeline.frame_at(hit_effect_elapsed_seconds(age, long_effect, timeline.total_ms));
}

HitLeafResult inspect_hit_effect_leaf(const uint8_t* node, HitLeafCustom& out) noexcept {
    out = {};
    if (!node || !config.hit_effects_enabled() || !target::selected || !gd::game)
        return HitLeafResult::Native;
    const auto& p = target::get();
    if (!p.hit_effect_2d_table || !p.hit_effect_2d_short_age || !p.hit_effect_2d_long_age)
        return HitLeafResult::Native;

    const bool is_guitar = is_guitar_cabinet();
    LaneAsset* asset = nullptr;
    const std::wstring* path = nullptr;
    const wchar_t* label = nullptr;
    if (!hit_effect_spec_for_instrument(is_guitar, asset, path, label))
        return HitLeafResult::Native;

    const auto* tbl = static_cast<const uint8_t* const*>(at(p.hit_effect_2d_table));
    if (!tbl || (!tbl[0] && !tbl[360]))
        return HitLeafResult::Native;

    std::lock_guard lk(hit_effect_mutex);
    refresh_hit_leaf_cache(tbl, is_guitar ? 5u : 9u);
    const HitLeafSlot* slot = hit_leaf_cache.find_ptr(node);
    if (!slot)
        return HitLeafResult::Native;
    if (!asset->ensure_decoded(*path, label))
        return HitLeafResult::Native;
    if (slot->kind == HitLeafKind::BurstSecondary)
        return HitLeafResult::Suppress;

    constexpr size_t kPlayerStrideBytes = 2880;
    int age = 1;
    bool long_effect = false;
    if (slot->kind == HitLeafKind::BurstPrimary) {
        const auto* base =
            static_cast<const uint8_t*>(at(p.hit_effect_2d_short_age)) + size_t(slot->player) * kPlayerStrideBytes;
        age = *reinterpret_cast<const int*>(base + size_t(slot->lane) * sizeof(int));
    } else {
        const auto* base =
            static_cast<const uint8_t*>(at(p.hit_effect_2d_long_age)) + size_t(slot->player) * kPlayerStrideBytes;
        if (slot->sub == 1) {
            const int active0 = *reinterpret_cast<const int*>(base + size_t(slot->lane) * 2 * sizeof(int));
            const int age0 = *reinterpret_cast<const int*>(base + size_t(slot->lane) * 2 * sizeof(int) +
                                                           target::layout::hit_long_age);
            if (active0 != 0 && age0 <= 12)
                return HitLeafResult::Suppress;
        }
        age = *reinterpret_cast<const int*>(base + (size_t(slot->lane) * 2 + slot->sub) * sizeof(int) +
                                            target::layout::hit_long_age);
        long_effect = true;
    }

    const double elapsed = hit_effect_elapsed_seconds(age, long_effect, asset->timeline.total_ms);
    IDirect3DTexture9* tex = asset->texture_at(*path, label, elapsed);
    if (!tex)
        return HitLeafResult::Native;
    out.texture = tex;
    out.width = asset->anim.width;
    out.height = asset->anim.height;
    return HitLeafResult::Custom;
}

void register_hit_effect_hooks(const target::Profile& p, std::vector<InlineHook>& hooks) {
    if (!config.hit_effects_enabled())
        return;
    if (config.guitar_hit_effect_enabled()) {
        if (matches(p.hit_effect_3d_gf_update))
            hooks.push_back({&p.hit_effect_3d_gf_update, on_hit_effect_3d_gf});
        else
            log("Notes: GuitarFreaks 3D hit-effect hook disabled, signature mismatch");
    }
    if (config.drum_hit_effect_enabled()) {
        if (matches(p.hit_effect_3d_dm_update))
            hooks.push_back({&p.hit_effect_3d_dm_update, on_hit_effect_3d_dm});
        else
            log("Notes: DrumMania 3D hit-effect hook disabled, signature mismatch");
    }
}

int parse_hit_effect_afp_texture(const char* name) noexcept {
    if (!name)
        return -1;
    if (std::strncmp(name, "GDG_ATK", 7) != 0 && std::strncmp(name, "DGM_ATK", 7) != 0)
        return -1;
    auto dig = [](char c) noexcept { return c >= '0' && c <= '9'; };
    if (!dig(name[7]) || !dig(name[8]) || !dig(name[9]) || name[10] != '_' || !dig(name[11]) || !dig(name[12]) ||
        name[13] != '_' || !dig(name[14]) || !dig(name[15]) || name[16] != '\0')
        return -1;
    const int part = (name[11] - '0') * 10 + (name[12] - '0');
    const int frame = (name[14] - '0') * 10 + (name[15] - '0');
    if (part == 0 && frame >= 0 && frame < 8)
        return frame;
    if (part == 2 && frame >= 0 && frame < 8)
        return 8 + frame;
    if (part == 1 || (part >= 3 && part <= 6))
        return 16;
    return -1;
}

bool hit_effect_afp_ready() noexcept {
    if (!config.hit_effects_enabled() || !target::selected || !gd::game)
        return false;
    const int inst = active_3d_instrument.load(std::memory_order_relaxed);
    const bool is_guitar = inst ? (inst == 1) : is_guitar_cabinet();
    LaneAsset* asset = nullptr;
    const std::wstring* path = nullptr;
    const wchar_t* label = nullptr;
    if (!hit_effect_spec_for_instrument(is_guitar, asset, path, label))
        return false;
    std::lock_guard lk(hit_effect_mutex);
    return asset->ensure_decoded(*path, label);
}

uint32_t hit_effect_afp_tex_id(int parsed_kind) noexcept {
    if (parsed_kind >= 0 && parsed_kind < 16)
        return kHitEffectAfpTexBase + static_cast<uint32_t>(parsed_kind);
    return kHitEffectAfpSuppressTexId;
}

IDirect3DTexture9* hit_effect_afp_texture(uint32_t tex_id, IDirect3DDevice9* dev, unsigned& width,
                                          unsigned& height) noexcept {
    width = 0;
    height = 0;
    if (tex_id < kHitEffectAfpTexBase || tex_id >= kHitEffectAfpSuppressTexId || !dev)
        return nullptr;
    const int inst = active_3d_instrument.load(std::memory_order_relaxed);
    const bool is_guitar = inst ? (inst == 1) : is_guitar_cabinet();
    LaneAsset* asset = nullptr;
    const std::wstring* path = nullptr;
    const wchar_t* label = nullptr;
    if (!hit_effect_spec_for_instrument(is_guitar, asset, path, label))
        return nullptr;
    std::lock_guard lk(hit_effect_mutex);
    if (!asset->ensure_decoded(*path, label))
        return nullptr;
    const int frame = static_cast<int>((tex_id - kHitEffectAfpTexBase) & 7u);
    const double elapsed = hit_effect_elapsed_seconds(frame + 1, false, asset->timeline.total_ms);
    IDirect3DTexture9* tex = asset->texture_at(*path, label, elapsed, dev);
    if (tex) {
        width = asset->anim.width;
        height = asset->anim.height;
    }
    return tex;
}
} // namespace gd::notes
