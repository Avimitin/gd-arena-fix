#include "shutters.h"
#include "backgrounds.h"
#include "characters.h"
#include "frame_profile.h"
#include "notes.h"
#include "video_transfer.h"
#include "webp_image.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <memory>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#include <wincodec.h>
#include <wrl/client.h>

#define WHEN(c, ...) ((void)((c) && ((__VA_ARGS__), 1)))
#define FN(sig, ...)                                                                                                   \
    sig {                                                                                                              \
        __VA_ARGS__;                                                                                                   \
    }
#define HK(name, sig, ...) constexpr auto name = +[] sig { __VA_ARGS__; }

namespace gd::shutters {
namespace {
using Microsoft::WRL::ComPtr;
using winrt::check_hresult;
using Clock = std::chrono::steady_clock;
namespace transfer = backgrounds::transfer;

enum SlotIndex : size_t { GF_Hidden = 0, GF_Sudden = 1, DM_Hidden = 2, DM_Sudden = 3, SlotCount = 4 };
constexpr const char* synthetic_names[SlotCount]{"__GD_SHT_0__", "__GD_SHT_1__", "__GD_SHT_2__", "__GD_SHT_3__"};
constexpr uint32_t synthetic_tex_base = 0x7FFF00;

FN(int parse_synthetic_name(const char* name) noexcept, if (!name || std::strncmp(name, "__GD_SHT_", 9) != 0) return -1;
   return (name[9] >= '0' && name[9] <= '3' && name[10] == '_' && name[11] == '_' && name[12] == '\0')
              ? int(name[9] - '0')
              : -1)

FN(std::wstring normalize_path_key(const std::wstring& path),
   std::wstring out = std::filesystem::path(path).lexically_normal().wstring();
   for (auto& ch : out) ch = (ch == L'/') ? L'\\' : wchar_t(std::towlower(ch)); return out)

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
    unsigned width{}, height{}, aperture_w{}, aperture_h{};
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
       WHEN(sub != MFVideoFormat_NV12 || w < 2 || h < 2 || w > 4096 || h > 4096 || uint64_t(w) * h > 4096ull * 2160ull,
            throw std::runtime_error("unsupported shutter video format"));
       MFVideoArea vis{};
       WHEN(FAILED(type->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE, reinterpret_cast<BYTE*>(&vis), sizeof(vis), &bytes)) ||
                bytes != sizeof(vis) || vis.OffsetX.value < 0 || vis.OffsetY.value < 0 || vis.Area.cx < 2 ||
                vis.Area.cy < 2 || unsigned(vis.Area.cx) > w || unsigned(vis.Area.cy) > h ||
                unsigned(vis.OffsetX.value) > w - unsigned(vis.Area.cx) ||
                unsigned(vis.OffsetY.value) > h - unsigned(vis.Area.cy),
            (vis = {}, vis.Area = {LONG(w), LONG(h)}));
       RECT area{vis.OffsetX.value, vis.OffsetY.value, vis.OffsetX.value + vis.Area.cx,
                 vis.OffsetY.value + vis.Area.cy};
       const bool hd = MFGetAttributeUINT32(type.Get(), MF_MT_YUV_MATRIX,
                                            std::max(w, h) >= 720
                                                ? MFVideoTransferMatrix_BT709
                                                : MFVideoTransferMatrix_BT601) == MFVideoTransferMatrix_BT709;
       const bool full = MFGetAttributeUINT32(type.Get(), MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235) ==
                         MFNominalRange_0_255;
       WHEN(configured &&
                (w != width || h != height || !EqualRect(&source, &area) || hd != bt709 || full != full_range),
            throw std::runtime_error("shutter video format changed"));
       width = w; height = h; source = area; aperture_w = unsigned(area.right - area.left);
       aperture_h = unsigned(area.bottom - area.top); bt709 = hd; full_range = full)
    FN(int convert(transfer::Queue& q, IMFSample* sample), ComPtr<IMFMediaBuffer> buf; ComPtr<IMFDXGIBuffer> surf;
       ComPtr<ID3D11Texture2D> tex; UINT slice{}; check_hresult(sample->GetBufferByIndex(0, &buf));
       check_hresult(buf.As(&surf)); check_hresult(surf->GetResource(IID_PPV_ARGS(&tex)));
       check_hresult(surf->GetSubresourceIndex(&slice)); D3D11_TEXTURE2D_DESC d{}; tex->GetDesc(&d);
       WHEN(!transfer::decoder_surface(d, slice, width, height),
            throw std::runtime_error("expected a hardware NV12 decoder surface"));
       WHEN(!configured, (writer.open(q, width, height, source, bt709, full_range), configured = true,
                          log("Shutters: DXVA NV12 decoder surface %ux%u (aperture %ux%u), GPU processing to %ux%u",
                              d.Width, d.Height, aperture_w, aperture_h, q.width, q.height)));
       return writer.convert(q, tex.Get(), slice))
};

class AlphaUpload {
    ComPtr<IDirect3DTexture9> display, staging;
    unsigned width = 0, height = 0;

  public:
    HRESULT upload(IDirect3DDevice9* dev, const backgrounds::Frame& f) {
        if (!dev || !f.width || !f.height || f.width > 1920 || f.height > 1920 ||
            f.pixels.size() != size_t(f.width) * f.height * 4)
            return E_INVALIDARG;
        WHEN(f.width != width || f.height != height, (*this = {}, width = f.width, height = f.height));
        HRESULT hr = S_OK;
        if (!display &&
            FAILED(hr = dev->CreateTexture(width, height, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &display, nullptr)))
            return hr;
        D3DLOCKED_RECT dst{};
        if ((!staging && FAILED(hr = dev->CreateTexture(width, height, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM,
                                                        &staging, nullptr))) ||
            FAILED(hr = staging->LockRect(0, &dst, nullptr, 0)))
            return hr;
        for (unsigned y = 0, stride = width * 4; y < height; ++y)
            memcpy(static_cast<BYTE*>(dst.pBits) + size_t(y) * dst.Pitch, f.pixels.data() + size_t(y) * stride, stride);
        return FAILED(hr = staging->UnlockRect(0)) ? hr : dev->UpdateTexture(staging.Get(), display.Get());
    }
    IDirect3DTexture9* get() const {
        return display.Get();
    }
};
} // namespace

backgrounds::Frame load_shutter_image(const wchar_t* file) {
    WHEN(!file || !*file, throw std::runtime_error("missing shutter image path"));
    struct Com {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        FN(~Com(), WHEN(SUCCEEDED(hr), CoUninitialize()))
    } com;
    ComPtr<IWICImagingFactory> fac;
    ComPtr<IWICBitmapDecoder> dec;
    ComPtr<IWICBitmapSource> orig;
    ComPtr<IWICFormatConverter> conv;
    UINT w = 0, h = 0;
    check_hresult(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fac)));
    const HRESULT hr =
        fac->CreateDecoderFromFilename(file, nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec);
    if (SUCCEEDED(hr)) {
        ComPtr<IWICBitmapFrameDecode> frm;
        check_hresult(dec->GetFrame(0, &frm));
        check_hresult(frm->GetSize(&w, &h));
        orig = frm;
    } else {
        const auto bytes = characters::read_file(file, 64 << 20);
        WHEN(!webp::has_riff_magic(bytes), check_hresult(hr));
        orig = webp::decode_first_frame(fac.Get(), bytes, false, w, h);
    }
    WHEN(!w || !h || w > 16384 || h > 16384 || uint64_t(w) * h > 64000000ull,
         throw std::runtime_error("invalid shutter image size"));
    UINT tw = w, th = h;
    if (w > 1920 || h > 1920) {
        if (w >= h) {
            tw = 1920;
            th = std::max(1u, UINT((uint64_t(h) * 1920 + w / 2) / w));
        } else {
            th = 1920;
            tw = std::max(1u, UINT((uint64_t(w) * 1920 + h / 2) / h));
        }
    }
    ComPtr<IWICBitmapSource> src = orig;
    if (tw != w || th != h) {
        ComPtr<IWICBitmapScaler> sc;
        check_hresult(fac->CreateBitmapScaler(&sc));
        check_hresult(sc->Initialize(orig.Get(), tw, th, WICBitmapInterpolationModeFant));
        src = sc;
    }
    check_hresult(fac->CreateFormatConverter(&conv));
    check_hresult(conv->Initialize(src.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0,
                                   WICBitmapPaletteTypeCustom));
    backgrounds::Frame f;
    f.width = tw;
    f.height = th;
    f.pixels.resize(size_t(tw) * th * 4);
    check_hresult(conv->CopyPixels(nullptr, tw * 4, UINT(f.pixels.size()), f.pixels.data()));
    return f;
}

UvRect cover_uv(unsigned src_w, unsigned src_h, float dst_w, float dst_h) noexcept {
    if (!src_w || !src_h || !std::isfinite(dst_w) || !std::isfinite(dst_h) || !(std::abs(dst_w) > 1e-4f) ||
        !(std::abs(dst_h) > 1e-4f))
        return {0.f, 0.f, 1.f, 1.f};
    const float src_aspect = float(src_w) / float(src_h), dst_aspect = std::abs(dst_w) / std::abs(dst_h);
    if (src_aspect > dst_aspect) {
        const float vis_w = dst_aspect / src_aspect, pad = (1.f - vis_w) * .5f;
        return {pad, 0.f, 1.f - pad, 1.f};
    }
    if (src_aspect < dst_aspect) {
        const float vis_h = src_aspect / dst_aspect, pad = (1.f - vis_h) * .5f;
        return {0.f, pad, 1.f, 1.f - pad};
    }
    return {0.f, 0.f, 1.f, 1.f};
}

namespace {
class ShutterStream {
    struct State {
        std::mutex mutex;
        std::condition_variable wake;
        std::atomic_bool cancelled{}, failed{};
        std::atomic<unsigned> source_w{0}, source_h{0};
        bool fresh = false;
        backgrounds::Frame latest;
        transfer::Queue queue;
        FN(bool wait(Clock::time_point until), std::unique_lock lk(mutex);
           return wake.wait_until(lk, until, [this] { return cancelled.load(); }))
        FN(
            void decode(const std::wstring& file),
            WHEN(!std::filesystem::is_regular_file(file), throw std::runtime_error("missing shutter media"));
            const auto k = kind(file); if (k == Kind::Image) {
                auto f = load_shutter_image(file.c_str());
                source_w.store(f.width, std::memory_order_release);
                source_h.store(f.height, std::memory_order_release);
                std::lock_guard g(mutex);
                return std::swap(latest, f), (void)(fresh = true);
            } WHEN(k != Kind::Video, throw std::runtime_error("unknown shutter format"));
            Video vid(file.c_str()); source_w.store(vid.aperture_w, std::memory_order_release);
            source_h.store(vid.aperture_h, std::memory_order_release); Clock::time_point start;
            LONGLONG first = 0, end = 0; bool started = false; unsigned empty = 0; while (!cancelled) {
                ComPtr<IMFSample> smp;
                DWORD flags{};
                LONGLONG ts{};
                {
                    profile::Scope span{"Shutter video read"};
                    check_hresult(vid.reader->ReadSample(Video::stream, 0, nullptr, &flags, &ts, &smp));
                }
                WHEN(flags & MF_SOURCE_READERF_ERROR, throw std::runtime_error("shutter decoder error"));
                WHEN(flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED,
                     (vid.format(), source_w.store(vid.aperture_w, std::memory_order_release),
                      source_h.store(vid.aperture_h, std::memory_order_release)));
                if (smp) {
                    empty = 0, WHEN(!started, (first = ts, start = Clock::now(), started = true));
                    LONGLONG dur = 0;
                    smp->GetSampleDuration(&dur);
                    WHEN(ts < first || ts - first > 864000000000LL,
                         throw std::runtime_error("invalid shutter video timestamp"));
                    const auto off = (ts - first) / 10;
                    end = off + std::clamp<LONGLONG>(dur / 10, 1000, 1000000);
                    const int slot = (profile::Scope{"Shutter worker transfer"}, vid.convert(queue, smp.Get()));
                    if (wait(start + std::chrono::microseconds(off)))
                        return WHEN(slot >= 0, queue.available[slot] = true);
                    transfer::Writer::publish(queue, slot);
                } else
                    WHEN(++empty > 256, throw std::runtime_error("no shutter video samples"));
                if (flags & MF_SOURCE_READERF_ENDOFSTREAM) {
                    WHEN(!started, throw std::runtime_error("empty shutter video"));
                    if (wait(start + std::chrono::microseconds(std::max<LONGLONG>(end, 16000))))
                        return;
                    PROPVARIANT z{};
                    z.vt = VT_I8, check_hresult(vid.reader->SetCurrentPosition(GUID_NULL, z)), started = false;
                }
            })
    };
    std::shared_ptr<State> state;
    std::mutex d3d_mutex;
    AlphaUpload texture;
    backgrounds::Frame still;
    std::unique_ptr<transfer::Reader> reader;
    bool logged_ready = false;

    bool take(backgrounds::Frame& f) {
        std::lock_guard g(state->mutex);
        return state->fresh && (std::swap(f, state->latest), state->fresh = false, true);
    }

  public:
    explicit ShutterStream(const std::wstring& path, bool bad = false) : state(std::make_shared<State>()) {
        if (bad) {
            state->failed = true;
            return;
        }
        WHEN(kind(path) == Kind::Video, (reader = std::make_unique<transfer::Reader>(), state->queue.enabled = true));
        std::thread([s = state, path] {
            try {
                winrt::init_apartment();
                struct Apt {
                    FN(~Apt(), winrt::uninit_apartment())
                } apt;
                s->decode(path);
            } catch (const winrt::hresult_error& e) {
                log("Shutters: media error %08lx (%ls), keeping original", long(e.code()), path.c_str());
                s->failed = true;
            } catch (const std::exception& e) {
                log("Shutters: %s (%ls), keeping original", e.what(), path.c_str());
                s->failed = true;
            } catch (...) {
                s->failed = true;
            }
        }).detach();
    }
    ~ShutterStream() {
        state->cancelled = true;
        state->queue.enabled = false;
        state->wake.notify_one();
    }
    ShutterStream(const ShutterStream&) = delete;
    ShutterStream& operator=(const ShutterStream&) = delete;

    bool failed() const noexcept {
        return state->failed.load(std::memory_order_acquire);
    }
    void dimensions(unsigned& w, unsigned& h) const noexcept {
        w = state->source_w.load(std::memory_order_acquire);
        h = state->source_h.load(std::memory_order_acquire);
    }
    IDirect3DTexture9* get() {
        std::lock_guard lk(d3d_mutex);
        return reader ? reader->get() : texture.get();
    }
    IDirect3DTexture9* advance(IDirect3DDevice9* dev) {
        if (!dev || failed())
            return nullptr;
        std::lock_guard lk(d3d_mutex);
        const HRESULT hr =
            reader ? reader->advance(dev, state->queue) : (take(still) ? texture.upload(dev, still) : S_FALSE);
        if (FAILED(hr)) {
            log("Shutters: texture upload failed (%08lx), keeping original", hr);
            state->failed = true;
            state->cancelled = true;
            state->queue.enabled = false;
            state->wake.notify_one();
            return nullptr;
        }
        auto* tex = reader ? reader->get() : texture.get();
        if (hr == S_OK && tex && !logged_ready) {
            unsigned sw = 0, sh = 0;
            dimensions(sw, sh);
            log("Shutters: ready %u x %u (%s)", sw, sh, reader ? "shared GPU video" : "alpha image");
            logged_ready = true;
        }
        return tex;
    }
};

std::mutex state_mutex;
std::vector<std::pair<std::wstring, std::shared_ptr<ShutterStream>>> unique_streams;
std::shared_ptr<ShutterStream> slot_streams[SlotCount];
std::wstring slot_paths[SlotCount];
thread_local IDirect3DTexture9* active_legacy_tex = nullptr;

void*(__fastcall* original_afp_clip_texture)(uint32_t*, const char*) = nullptr;
int64_t(__fastcall* original_dm_shutter_init)(int) = nullptr;
char(__fastcall* original_afp_texture_query)(uint8_t*, const char*) = nullptr;
int64_t(__fastcall* original_afp_bind_texture)(uint8_t*, uint32_t, uintptr_t) = nullptr;
int64_t(__fastcall* original_afp_draw_prim)(const float*, int, int*, uintptr_t) = nullptr;
void*(__fastcall* original_sprite_leaf_draw)(uint8_t*) = nullptr;

std::shared_ptr<ShutterStream> ensure_stream_locked(size_t slot) {
    if (slot >= SlotCount)
        return nullptr;
    const auto& path = config.shutters.resolve(slot >= 2, (slot & 1) != 0);
    if (path.empty()) {
        slot_paths[slot].clear();
        slot_streams[slot].reset();
        return nullptr;
    }
    if (slot_streams[slot] && slot_paths[slot] == path)
        return slot_streams[slot];
    slot_paths[slot] = path;
    const auto key = normalize_path_key(path);
    for (const auto& [k, existing] : unique_streams)
        if (k == key)
            return slot_streams[slot] = existing;
    std::error_code ec;
    const bool valid = kind(path) != Kind::Invalid && std::filesystem::is_regular_file(path, ec);
    WHEN(!valid, log("Shutters: unavailable or unsupported file (%ls), keeping original", path.c_str()));
    auto created = std::make_shared<ShutterStream>(path, !valid);
    unique_streams.emplace_back(key, created);
    return slot_streams[slot] = std::move(created);
}

bool slot_usable(size_t slot) {
    std::lock_guard lk(state_mutex);
    const auto s = ensure_stream_locked(slot);
    return s && !s->failed();
}

IDirect3DTexture9* stream_texture(size_t slot, IDirect3DDevice9* dev) {
    std::shared_ptr<ShutterStream> s;
    {
        std::lock_guard lk(state_mutex);
        s = ensure_stream_locked(slot);
    }
    if (!s || s->failed())
        return nullptr;
    if (auto* tex = s->get())
        return tex;
    return dev ? s->advance(dev) : nullptr;
}

void stream_dimensions(size_t slot, unsigned& w, unsigned& h) {
    std::shared_ptr<ShutterStream> s;
    {
        std::lock_guard lk(state_mutex);
        s = slot < SlotCount ? slot_streams[slot] : nullptr;
    }
    w = h = 0;
    if (s && !s->failed())
        s->dimensions(w, h);
}

std::string native_shutter_names[SlotCount];

HK(
    afp_clip_texture, (uint32_t* clip, const char* name)->void*, if (clip && name && parse_synthetic_name(name) < 0) {
        const auto& p = target::get();
        const auto* c0 = static_cast<const uint32_t*>(at(p.gf_shutter_clips));
        const auto* c1 = static_cast<const uint32_t*>(at(p.gf_shutter_clips + 16));
        const auto* d0 = static_cast<const uint32_t*>(at(p.dm_shutter_clips));
        const auto* d1 = static_cast<const uint32_t*>(at(p.dm_shutter_clips + 16));
        int slot = -1;
        if (clip == c0 || clip == c1) {
            const int idx = (clip == c0) ? 0 : 1;
            const uint32_t h0 = *static_cast<const uint32_t*>(at(p.gf_shutter_parents + 8));
            const uint32_t h1 = *static_cast<const uint32_t*>(at(p.gf_shutter_parents + 24));
            const uint32_t k0 = c0[2], k1 = c1[2];
            const bool c0_is_sudden = (!h0 || !h1 || !k0 || !k1) || ((k0 < k1) == (h0 < h1));
            const bool is_sudden = (idx == 0) ? c0_is_sudden : !c0_is_sudden;
            slot = is_sudden ? int(GF_Sudden) : int(GF_Hidden);
        } else if (clip == d0 || clip == d1) {
            slot = (clip == d0) ? int(DM_Sudden) : int(DM_Hidden);
        }
        if (slot >= 0) {
            {
                std::lock_guard lk(state_mutex);
                native_shutter_names[slot] = name;
            }
            if (slot_usable(size_t(slot)))
                return original_afp_clip_texture(clip, synthetic_names[slot]);
        }
    } return original_afp_clip_texture(clip, name));

HK(
    dm_shutter_init, (int skin)->int64_t, const auto res = original_dm_shutter_init(skin);
    if (!original_afp_clip_texture) return res; const auto& p = target::get(); char dm_name[32]{};
    std::snprintf(dm_name, sizeof(dm_name), "DGM_SHUTTER%03d_00", skin >= 0 && skin < 1000 ? skin : 98);
    for (int i = 0; i < 2; ++i) {
        const bool is_sudden = (i == 0);
        const size_t slot = is_sudden ? DM_Sudden : DM_Hidden;
        {
            std::lock_guard lk(state_mutex);
            if (native_shutter_names[slot].empty())
                native_shutter_names[slot] = dm_name;
        }
        if (slot_usable(slot)) {
            auto* clip = static_cast<uint32_t*>(at(p.dm_shutter_clips + size_t(i) * 16));
            original_afp_clip_texture(clip, synthetic_names[slot]);
        }
    } return res);

HK(
    afp_texture_query, (uint8_t* out, const char* name)->char, const int slot = parse_synthetic_name(name);
    if (slot >= 0) {
        if (!out || !slot_usable(size_t(slot)))
            return 0;
        std::string nat;
        {
            std::lock_guard lk(state_mutex);
            nat = native_shutter_names[slot];
        }
        const uint32_t id = synthetic_tex_base + uint32_t(slot);
        if (!nat.empty() && original_afp_texture_query(out, nat.c_str())) {
            memcpy(out, &id, sizeof(id));
            return 1;
        }
        const uint16_t w = slot < 2 ? 560 : 880;
        const uint16_t vals[6]{w, 1080, 0, w, 0, 1080};
        memcpy(out, &id, sizeof(id));
        memcpy(out + 4, vals, sizeof(vals));
        return 1;
    } const int hit_kind = notes::parse_hit_effect_afp_texture(name);
    if (hit_kind >= 0 && notes::hit_effect_afp_ready()) {
        if (!out || !original_afp_texture_query(out, name))
            return 0;
        const uint32_t id = notes::hit_effect_afp_tex_id(hit_kind);
        memcpy(out, &id, sizeof(id));
        return 1;
    } return original_afp_texture_query(out, name));

HK(
    afp_bind_texture, (uint8_t* ctx, uint32_t tex_id, uintptr_t shader_info)->int64_t,
    const bool is_shutter = ctx && tex_id >= synthetic_tex_base && tex_id < synthetic_tex_base + SlotCount;
    const bool is_hit = ctx && tex_id >= notes::kHitEffectAfpTexBase && tex_id < notes::kHitEffectAfpTexEnd;
    if (is_shutter || is_hit) {
        const auto res = original_afp_bind_texture(ctx, 0, shader_info);
        if (is_hit && tex_id == notes::kHitEffectAfpSuppressTexId)
            return res;
        auto* dev = *reinterpret_cast<IDirect3DDevice9* const*>(ctx + 98304);
        unsigned unused_w = 0, unused_h = 0;
        IDirect3DTexture9* tex = is_shutter ? stream_texture(tex_id - synthetic_tex_base, dev)
                                            : notes::hit_effect_afp_texture(tex_id, dev, unused_w, unused_h);
        if (dev && tex) {
            dev->SetTexture(0, tex);
            dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
            dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
            dev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
            dev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
        }
        return res;
    } return original_afp_bind_texture(ctx, tex_id, shader_info));

HK(
    afp_draw_prim, (const float* verts, int vert_count, int* draw_cmd, uintptr_t shader_info)->int64_t,
    if (draw_cmd && uint32_t(draw_cmd[2]) == notes::kHitEffectAfpSuppressTexId) return 0;
    const bool is_shutter = verts && vert_count >= 4 && vert_count <= 4096 && draw_cmd &&
                            uint32_t(draw_cmd[2]) >= synthetic_tex_base &&
                            uint32_t(draw_cmd[2]) < synthetic_tex_base + SlotCount;
    const bool is_hit = verts && vert_count >= 4 && vert_count <= 4096 && draw_cmd &&
                        uint32_t(draw_cmd[2]) >= notes::kHitEffectAfpTexBase &&
                        uint32_t(draw_cmd[2]) < notes::kHitEffectAfpSuppressTexId;
    if (is_shutter || is_hit) {
        const uint32_t tex_id = uint32_t(draw_cmd[2]);
        const uint8_t fmt = uint8_t(draw_cmd[1]);
        const size_t stride = ((fmt & 8) ? 2u : 0u) + ((fmt & 0x10) ? 2u : 0u) + ((fmt & 4) ? 1u : 0u) +
                              ((fmt & 2) ? 3u : ((fmt & 1) ? 2u : 0u));
        unsigned src_w = 0, src_h = 0;
        if (is_shutter)
            stream_dimensions(tex_id - synthetic_tex_base, src_w, src_h);
        else
            (void)notes::hit_effect_afp_texture(tex_id, characters::device(), src_w, src_h);
        if ((fmt & 8) && stride >= 4 && src_w && src_h) {
            static thread_local std::vector<float> scratch;
            const size_t count = size_t(vert_count);
            scratch.assign(verts, verts + count * stride);
            float u_min = scratch[0], u_max = scratch[0], v_min = scratch[1], v_max = scratch[1];
            for (size_t i = 1; i < count; ++i) {
                const float u = scratch[i * stride], v = scratch[i * stride + 1];
                u_min = std::min(u_min, u), u_max = std::max(u_max, u);
                v_min = std::min(v_min, v), v_max = std::max(v_max, v);
            }
            float dst_w = 0.f, dst_h = 0.f;
            float x_min = 0.f, x_max = 0.f, y_min = 0.f, y_max = 0.f;
            const size_t pos_off = (fmt & 3) ? (stride - ((fmt & 2) ? 3u : 2u)) : 0u;
            if (fmt & 3) {
                const float u0 = scratch[0], v0 = scratch[1];
                const float x0 = scratch[pos_off], y0 = scratch[pos_off + 1];
                x_min = x0, x_max = x0, y_min = y0, y_max = y0;
                for (size_t i = 1; i < count; ++i) {
                    const float u = scratch[i * stride], v = scratch[i * stride + 1];
                    const float x = scratch[i * stride + pos_off], y = scratch[i * stride + pos_off + 1];
                    x_min = std::min(x_min, x), x_max = std::max(x_max, x);
                    y_min = std::min(y_min, y), y_max = std::max(y_max, y);
                    const float du = std::abs(u - u0), dv = std::abs(v - v0);
                    const float dist = std::hypot(x - x0, y - y0);
                    if (du > 1e-4f && dv <= 1e-4f)
                        dst_w = std::max(dst_w, dist);
                    else if (dv > 1e-4f && du <= 1e-4f)
                        dst_h = std::max(dst_h, dist);
                }
                if (!(dst_w > 1.f) || !(dst_h > 1.f))
                    dst_w = x_max - x_min, dst_h = y_max - y_min;
            }
            if (!(dst_w > 1.f) || !(dst_h > 1.f) || !std::isfinite(dst_w) || !std::isfinite(dst_h)) {
                dst_w = is_shutter ? ((tex_id - synthetic_tex_base) < 2 ? 360.f : 780.f) : 256.f;
                dst_h = is_shutter ? 1080.f : 256.f;
            }
            const auto uv = is_shutter ? cover_uv(src_w, src_h, dst_w, dst_h) : UvRect{0.f, 0.f, 1.f, 1.f};
            if (is_hit && (fmt & 3) && src_w != src_h && (x_max - x_min) > 1.f && (y_max - y_min) > 1.f) {
                const float qw = x_max - x_min, qh = y_max - y_min;
                const float cx = 0.5f * (x_min + x_max), cy = 0.5f * (y_min + y_max);
                const float scale = std::min(qw / float(src_w), qh / float(src_h));
                const float sx = (float(src_w) * scale) / qw, sy = (float(src_h) * scale) / qh;
                for (size_t i = 0; i < count; ++i) {
                    scratch[i * stride + pos_off] = cx + (scratch[i * stride + pos_off] - cx) * sx;
                    scratch[i * stride + pos_off + 1] = cy + (scratch[i * stride + pos_off + 1] - cy) * sy;
                }
            }
            const float du = u_max - u_min, dv = v_max - v_min;
            for (size_t i = 0; i < count; ++i) {
                float& u = scratch[i * stride];
                float& v = scratch[i * stride + 1];
                const float tu = du > 1e-5f ? (u - u_min) / du : u;
                const float tv = dv > 1e-5f ? (v - v_min) / dv : v;
                u = uv.u0 + tu * (uv.u1 - uv.u0);
                v = uv.v0 + tv * (uv.v1 - uv.v0);
            }
            return original_afp_draw_prim(scratch.data(), vert_count, draw_cmd, shader_info);
        }
    } return original_afp_draw_prim(verts, vert_count, draw_cmd, shader_info));

void* draw_leaf_custom_tex(uint8_t* node, const target::Profile& p, IDirect3DDevice9* dev, IDirect3DTexture9* tex,
                           unsigned src_w, unsigned src_h, bool cover) {
    notes::flush_sprite_and_invalidate(p);

    static constexpr size_t uv_offs[4]{0x50, 0x68, 0x80, 0x98};
    static constexpr size_t pos_offs[4]{0x40, 0x58, 0x70, 0x88};
    float saved_uv[8]{};
    float saved_pos[8]{};
    for (size_t i = 0; i < 4; ++i) {
        memcpy(&saved_uv[i * 2], node + uv_offs[i], 2 * sizeof(float));
        memcpy(&saved_pos[i * 2], node + pos_offs[i], 2 * sizeof(float));
    }

    float u_min = saved_uv[0], u_max = saved_uv[0], v_min = saved_uv[1], v_max = saved_uv[1];
    float x_min = saved_pos[0], x_max = saved_pos[0], y_min = saved_pos[1], y_max = saved_pos[1];
    for (size_t i = 1; i < 4; ++i) {
        u_min = std::min(u_min, saved_uv[i * 2]), u_max = std::max(u_max, saved_uv[i * 2]);
        v_min = std::min(v_min, saved_uv[i * 2 + 1]), v_max = std::max(v_max, saved_uv[i * 2 + 1]);
        x_min = std::min(x_min, saved_pos[i * 2]), x_max = std::max(x_max, saved_pos[i * 2]);
        y_min = std::min(y_min, saved_pos[i * 2 + 1]), y_max = std::max(y_max, saved_pos[i * 2 + 1]);
    }
    const float sx = *reinterpret_cast<const float*>(node + 0x0C);
    const float sy = *reinterpret_cast<const float*>(node + 0x10);
    float dst_w = std::abs((x_max - x_min) * sx), dst_h = std::abs((y_max - y_min) * sy);
    if (!(dst_w > 1.f) || !(dst_h > 1.f) || !std::isfinite(dst_w) || !std::isfinite(dst_h))
        dst_w = cover ? 360.f : 128.f, dst_h = cover ? 720.f : 128.f;

    const auto uv = (cover && src_w && src_h) ? cover_uv(src_w, src_h, dst_w, dst_h) : UvRect{0.f, 0.f, 1.f, 1.f};
    if (!cover && src_w && src_h && (x_max - x_min) > 1.f && (y_max - y_min) > 1.f) {
        const float cx = 0.5f * (x_min + x_max), cy = 0.5f * (y_min + y_max);
        const float scale = std::min(dst_w / float(src_w), dst_h / float(src_h));
        const float fit_sx = (float(src_w) * scale) / dst_w, fit_sy = (float(src_h) * scale) / dst_h;
        for (size_t i = 0; i < 4; ++i) {
            const float fitted[2]{cx + (saved_pos[i * 2] - cx) * fit_sx, cy + (saved_pos[i * 2 + 1] - cy) * fit_sy};
            memcpy(node + pos_offs[i], fitted, sizeof(fitted));
        }
    }

    const float du = u_max - u_min, dv = v_max - v_min;
    for (size_t i = 0; i < 4; ++i) {
        const float tu = du > 1e-5f ? (saved_uv[i * 2] - u_min) / du : ((i & 1) ? 1.f : 0.f);
        const float tv = dv > 1e-5f ? (saved_uv[i * 2 + 1] - v_min) / dv : ((i >= 2) ? 1.f : 0.f);
        const float mapped[2]{uv.u0 + tu * (uv.u1 - uv.u0), uv.v0 + tv * (uv.v1 - uv.v0)};
        memcpy(node + uv_offs[i], mapped, sizeof(mapped));
    }

    struct RestoreScope {
        uint8_t* target;
        const float* orig_uv;
        const float* orig_pos;
        ~RestoreScope() noexcept {
            active_legacy_tex = nullptr;
            for (size_t i = 0; i < 4; ++i) {
                memcpy(target + uv_offs[i], &orig_uv[i * 2], 2 * sizeof(float));
                memcpy(target + pos_offs[i], &orig_pos[i * 2], 2 * sizeof(float));
            }
        }
    } restore{node, saved_uv, saved_pos};

    active_legacy_tex = tex;
    dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
    dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    dev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    dev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    auto* res = original_sprite_leaf_draw(node);
    notes::flush_sprite_and_invalidate(p);
    return res;
}

HK(
    sprite_leaf_draw, (uint8_t* node)->void*, namespace L = target::layout; const auto& p = target::get();
    if (node && (node[240] & 8) != 0) {
        if (config.shutters.enabled() && config.guitar_two_player && p.gf_legacy_records) {
            auto* s0 = *static_cast<uint8_t* const*>(at(p.gf_legacy_records + L::gf_legacy_sudden));
            auto* h0 = *static_cast<uint8_t* const*>(at(p.gf_legacy_records + L::gf_legacy_hidden));
            auto* s1 =
                *static_cast<uint8_t* const*>(at(p.gf_legacy_records + L::gf_legacy_sudden + L::gf_legacy_stride));
            auto* h1 =
                *static_cast<uint8_t* const*>(at(p.gf_legacy_records + L::gf_legacy_hidden + L::gf_legacy_stride));
            if (node == s0 || node == h0 || node == s1 || node == h1) {
                const size_t slot = (node == s0 || node == s1) ? GF_Sudden : GF_Hidden;
                auto* dev = characters::device();
                if (auto* tex = stream_texture(slot, dev); dev && tex) {
                    unsigned src_w = 0, src_h = 0;
                    stream_dimensions(slot, src_w, src_h);
                    return draw_leaf_custom_tex(node, p, dev, tex, src_w, src_h, true);
                }
            }
        }
        notes::HitLeafCustom custom;
        const auto act = notes::inspect_hit_effect_leaf(node, custom);
        if (act == notes::HitLeafResult::Suppress) {
            const uint8_t prev = node[240];
            node[240] = uint8_t(prev & ~uint8_t(8));
            auto* res = original_sprite_leaf_draw(node);
            node[240] = prev;
            return res;
        }
        if (act == notes::HitLeafResult::Custom) {
            if (auto* dev = characters::device(); dev && custom.texture)
                return draw_leaf_custom_tex(node, p, dev, custom.texture, custom.width, custom.height, false);
        }
    } return original_sprite_leaf_draw(node));

FN(bool matches(const target::Site& s),
   return s.address && s.signature.length && !memcmp(at(s.address), s.signature.storage.data(), s.signature.length))
} // namespace

void configure(const target::Profile& p, std::vector<DiagnosticHook>& hooks) {
    const bool want_shutters = config.shutters.enabled();
    const bool want_hits = config.hit_effects_enabled();
    if (!want_shutters && !want_hits)
        return;
    auto hk = [&](const target::Site& s, auto* fn, auto** orig) {
        hooks.push_back(bind_hook(s, reinterpret_cast<void*>(fn), reinterpret_cast<void**>(orig)));
    };
    const bool afp_ok = matches(p.afp_texture_query) && matches(p.afp_bind_texture) && matches(p.afp_draw_prim);
    if (want_shutters) {
        if (afp_ok && matches(p.afp_clip_texture) && matches(p.dm_shutter_init) && p.gf_shutter_clips &&
            p.gf_shutter_parents && p.dm_shutter_clips) {
            hk(p.afp_clip_texture, afp_clip_texture, &original_afp_clip_texture);
            hk(p.dm_shutter_init, dm_shutter_init, &original_dm_shutter_init);
            hk(p.afp_texture_query, afp_texture_query, &original_afp_texture_query);
            hk(p.afp_bind_texture, afp_bind_texture, &original_afp_bind_texture);
            hk(p.afp_draw_prim, afp_draw_prim, &original_afp_draw_prim);
        } else
            log("Shutters: AFP shutter hooks disabled, signature mismatch");
    } else if (want_hits) {
        if (afp_ok) {
            hk(p.afp_texture_query, afp_texture_query, &original_afp_texture_query);
            hk(p.afp_bind_texture, afp_bind_texture, &original_afp_bind_texture);
            hk(p.afp_draw_prim, afp_draw_prim, &original_afp_draw_prim);
        } else
            log("Notes: AFP hit-effect hooks disabled, signature mismatch");
    }
    const bool want_legacy_shutters = want_shutters && config.guitar_two_player && p.gf_legacy_records;
    const bool want_2d_hits = want_hits && p.hit_effect_2d_table;
    if (want_legacy_shutters || want_2d_hits) {
        if (matches(p.sprite_leaf_draw) && matches(p.sprite_batch_flush) && matches(p.sprite_d3d_flush))
            hk(p.sprite_leaf_draw, sprite_leaf_draw, &original_sprite_leaf_draw);
        else
            log("Shutters/Notes: sprite_leaf_draw hook disabled, signature mismatch");
    }
}

void update() {
    auto* dev = characters::device();
    if (!dev || !config.shutters.enabled())
        return;
    std::vector<std::shared_ptr<ShutterStream>> active;
    {
        std::lock_guard lk(state_mutex);
        active.reserve(SlotCount);
        for (size_t i = 0; i < SlotCount; ++i)
            if (auto s = ensure_stream_locked(i))
                if (std::find(active.begin(), active.end(), s) == active.end())
                    active.push_back(std::move(s));
    }
    for (auto& s : active)
        s->advance(dev);
}

IDirect3DBaseTexture9* substitute(IDirect3DBaseTexture9* original) {
    return active_legacy_tex ? active_legacy_tex : original;
}

void reset() {
    active_legacy_tex = nullptr;
    std::vector<std::pair<std::wstring, std::shared_ptr<ShutterStream>>> old_unique;
    std::shared_ptr<ShutterStream> old_slots[SlotCount];
    {
        std::lock_guard lk(state_mutex);
        old_unique.swap(unique_streams);
        for (size_t i = 0; i < SlotCount; ++i) {
            slot_paths[i].clear();
            old_slots[i] = std::move(slot_streams[i]);
        }
    }
}
} // namespace gd::shutters
#undef HK
#undef FN
#undef WHEN
