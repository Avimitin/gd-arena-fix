#include "backgrounds.h"
#include "frame_profile.h"
#include "video_transfer.h"
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <winrt/base.h>

namespace gd::backgrounds {
using Microsoft::WRL::ComPtr;
using winrt::check_hresult;
using Clock = std::chrono::steady_clock;
namespace {
struct Crop {
    unsigned x, y, width, height;
    Crop(unsigned w, unsigned h) {
        if (w < 2 || h < 2 || w > 16384 || h > 16384 || uint64_t(w) * h > 64000000)
            throw std::runtime_error("invalid background size");
        width = std::max(1u, std::min(w, h * 16 / 9));
        height = std::max(1u, std::min(h, w * 9 / 16));
        x = (w - width) / 2;
        y = (h - height) / 2;
    }
    void resize(Frame& frame) const {
        frame.width = std::min(width, 1920u);
        frame.height = std::min(height, 1080u);
        frame.pixels.resize(size_t(frame.width) * frame.height * 4);
    }
};

void image(const wchar_t* file, Frame& frame) {
    ComPtr<IWICImagingFactory> factory;
    check_hresult(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)));
    ComPtr<IWICBitmapDecoder> decoder;
    check_hresult(
        factory->CreateDecoderFromFilename(file, nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder));
    ComPtr<IWICBitmapFrameDecode> source;
    check_hresult(decoder->GetFrame(0, &source));
    UINT w, h;
    check_hresult(source->GetSize(&w, &h));
    const Crop crop(w, h);
    crop.resize(frame);
    WICRect rect{int(crop.x), int(crop.y), int(crop.width), int(crop.height)};
    ComPtr<IWICBitmapClipper> clip;
    check_hresult(factory->CreateBitmapClipper(&clip));
    check_hresult(clip->Initialize(source.Get(), &rect));
    ComPtr<IWICBitmapScaler> scaler;
    check_hresult(factory->CreateBitmapScaler(&scaler));
    check_hresult(scaler->Initialize(clip.Get(), frame.width, frame.height, WICBitmapInterpolationModeFant));
    ComPtr<IWICFormatConverter> convert;
    check_hresult(factory->CreateFormatConverter(&convert));
    check_hresult(convert->Initialize(scaler.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0,
                                      WICBitmapPaletteTypeCustom));
    check_hresult(convert->CopyPixels(nullptr, frame.width * 4, UINT(frame.pixels.size()), frame.pixels.data()));
}

struct MediaSession {
    MediaSession() {
        check_hresult(MFStartup(MF_VERSION, MFSTARTUP_LITE));
    }
    ~MediaSession() {
        MFShutdown();
    }
};

// Reject unsupported input before asking Media Foundation for decoded frames.
GUID decoder_profile(const GUID& codec) {
    if (codec == MFVideoFormat_H264 || codec == MFVideoFormat_H264_ES)
        return D3D11_DECODER_PROFILE_H264_VLD_NOFGT;
    if (codec == MFVideoFormat_HEVC || codec == MFVideoFormat_HEVC_ES)
        return D3D11_DECODER_PROFILE_HEVC_VLD_MAIN;
    if (codec == MFVideoFormat_VP90)
        return D3D11_DECODER_PROFILE_VP9_VLD_PROFILE0;
    if (codec == MFVideoFormat_VP80)
        return D3D11_DECODER_PROFILE_VP8_VLD;
    if (codec == MFVideoFormat_AV1)
        return D3D11_DECODER_PROFILE_AV1_VLD_PROFILE0;
    if (codec == MFVideoFormat_WVC1 || codec == MFVideoFormat_WMV3)
        return D3D11_DECODER_PROFILE_VC1_VLD;
    if (codec == MFVideoFormat_MPEG2)
        return D3D11_DECODER_PROFILE_MPEG2_VLD;
    if (codec == MFVideoFormat_MP4V)
        return D3D11_DECODER_PROFILE_MPEG4PT2_VLD_ADVSIMPLE_NOGMC;
    throw std::runtime_error("unsupported GPU video codec");
}

struct Video {
    MediaSession session;
    transfer::Writer writer;
    ComPtr<IMFDXGIDeviceManager> manager;
    ComPtr<IMFSourceReader> reader;
    unsigned width{}, height{};
    RECT source{};
    bool bt709{}, full_range{}, configured{};
    static constexpr DWORD stream = DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
    explicit Video(const wchar_t* file) {
        UINT token{};
        check_hresult(MFCreateDXGIDeviceManager(&token, &manager));
        check_hresult(manager->ResetDevice(writer.decoder_device(), token));
        ComPtr<IMFAttributes> options;
        check_hresult(MFCreateAttributes(&options, 3));
        check_hresult(options->SetUnknown(MF_SOURCE_READER_D3D_MANAGER, manager.Get()));
        check_hresult(options->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE));
        check_hresult(options->SetUINT32(MF_READWRITE_D3D_OPTIONAL, FALSE));
        check_hresult(MFCreateSourceReaderFromURL(file, options.Get(), &reader));
        check_hresult(reader->SetStreamSelection(DWORD(MF_SOURCE_READER_ALL_STREAMS), FALSE));
        check_hresult(reader->SetStreamSelection(stream, TRUE));
        ComPtr<IMFMediaType> native;
        check_hresult(reader->GetNativeMediaType(stream, 0, &native));
        GUID codec{};
        UINT32 w{}, h{};
        check_hresult(native->GetGUID(MF_MT_SUBTYPE, &codec));
        check_hresult(MFGetAttributeSize(native.Get(), MF_MT_FRAME_SIZE, &w, &h));
        writer.require_decoder(decoder_profile(codec), w, h);
        ComPtr<IMFMediaType> output;
        check_hresult(MFCreateMediaType(&output));
        check_hresult(output->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
        check_hresult(output->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12));
        check_hresult(reader->SetCurrentMediaType(stream, nullptr, output.Get()));
        format();
    }
    void format() {
        ComPtr<IMFMediaType> type;
        check_hresult(reader->GetCurrentMediaType(stream, &type));
        GUID subtype{};
        check_hresult(type->GetGUID(MF_MT_SUBTYPE, &subtype));
        UINT32 w{}, h{};
        check_hresult(MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &w, &h));
        if (subtype != MFVideoFormat_NV12 || w > 4096 || h > 4096 || uint64_t(w) * h > 4096 * 2160)
            throw std::runtime_error("unsupported video format");
        MFVideoArea visible{};
        UINT32 bytes{};
        if (FAILED(type->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE, reinterpret_cast<BYTE*>(&visible), sizeof(visible),
                                 &bytes)) ||
            bytes != sizeof(visible) || visible.OffsetX.value < 0 || visible.OffsetY.value < 0 || visible.Area.cx < 2 ||
            visible.Area.cy < 2 || unsigned(visible.Area.cx) > w || unsigned(visible.Area.cy) > h ||
            unsigned(visible.OffsetX.value) > w - visible.Area.cx ||
            unsigned(visible.OffsetY.value) > h - visible.Area.cy) {
            visible = {};
            visible.Area = {LONG(w), LONG(h)};
        }
        Crop crop(visible.Area.cx, visible.Area.cy);
        crop.x += visible.OffsetX.value;
        crop.y += visible.OffsetY.value;
        RECT area{LONG(crop.x), LONG(crop.y), LONG(crop.x + crop.width), LONG(crop.y + crop.height)};
        const bool hd = MFGetAttributeUINT32(type.Get(), MF_MT_YUV_MATRIX,
                                             h >= 720 ? MFVideoTransferMatrix_BT709 : MFVideoTransferMatrix_BT601) ==
                        MFVideoTransferMatrix_BT709;
        const bool full =
            MFGetAttributeUINT32(type.Get(), MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235) == MFNominalRange_0_255;
        if (configured &&
            (w != width || h != height || !EqualRect(&source, &area) || hd != bt709 || full != full_range))
            throw std::runtime_error("video format changed");
        width = w;
        height = h;
        source = area;
        bt709 = hd;
        full_range = full;
    }
    void send(transfer::Queue& queue, IMFSample* sample) {
        ComPtr<IMFMediaBuffer> buffer;
        check_hresult(sample->GetBufferByIndex(0, &buffer));
        ComPtr<IMFDXGIBuffer> surface;
        check_hresult(buffer.As(&surface));
        ComPtr<ID3D11Texture2D> texture;
        check_hresult(surface->GetResource(IID_PPV_ARGS(&texture)));
        UINT slice{};
        check_hresult(surface->GetSubresourceIndex(&slice));
        D3D11_TEXTURE2D_DESC desc{};
        texture->GetDesc(&desc);
        if (!transfer::decoder_surface(desc, slice, width, height))
            throw std::runtime_error("expected a hardware NV12 decoder surface");
        if (!configured) {
            writer.open(queue, width, height, source, bt709, full_range);
            configured = true;
            log("Background: DXVA NV12 decoder surface %ux%u, GPU processing to %ux%u", desc.Width, desc.Height,
                queue.width, queue.height);
        }
        writer.send(queue, texture.Get(), slice);
    }
};
} // namespace

struct Stream::State {
    std::mutex mutex;
    std::condition_variable wake;
    std::atomic_bool cancelled{}, failed{};
    bool fresh = false;
    Frame latest;
    transfer::Queue queue;
    void publish(Frame& frame) {
        std::lock_guard guard(mutex);
        std::swap(latest, frame);
        fresh = true;
    }
    bool wait(Clock::time_point until) {
        std::unique_lock lock(mutex);
        return wake.wait_until(lock, until, [this] { return cancelled.load(); });
    }
    void decode(const std::wstring& file) {
        Frame frame;
        if (!std::filesystem::is_regular_file(file))
            throw std::runtime_error("missing background");
        if (kind(file) == Kind::Image) {
            image(file.c_str(), frame);
            publish(frame);
            return;
        }
        if (kind(file) != Kind::Video)
            throw std::runtime_error("unknown format");
        Video video(file.c_str());
        Clock::time_point start;
        LONGLONG first = 0, end = 0;
        bool started = false;
        unsigned empty = 0;
        auto report_start = Clock::now();
        unsigned samples = 0;
        double read_ms = 0, transfer_ms = 0;
        while (!cancelled) {
            ComPtr<IMFSample> sample;
            DWORD flags{};
            LONGLONG stamp{};
            const auto begin_read = Clock::now();
            {
                profile::Scope span{"Video read"};
                check_hresult(video.reader->ReadSample(Video::stream, 0, nullptr, &flags, &stamp, &sample));
            }
            const auto end_read = Clock::now();
            if (flags & MF_SOURCE_READERF_ERROR)
                throw std::runtime_error("decoder error");
            if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED)
                video.format();
            if (sample) {
                empty = 0;
                if (!started) {
                    first = stamp;
                    start = Clock::now();
                    started = true;
                }
                LONGLONG duration = 0;
                sample->GetSampleDuration(&duration);
                if (stamp < first || stamp - first > 864000000000LL)
                    throw std::runtime_error("invalid video timestamp");
                const auto offset = (stamp - first) / 10;
                end = offset + std::clamp<LONGLONG>(duration / 10, 1000, 1000000);
                if (wait(start + std::chrono::microseconds(offset)))
                    return;
                const auto begin_transfer = Clock::now();
                {
                    profile::Scope span{"Worker transfer"};
                    video.send(queue, sample.Get());
                }
                const auto done = Clock::now();
                using Milliseconds = std::chrono::duration<double, std::milli>;
                read_ms += Milliseconds(end_read - begin_read).count();
                transfer_ms += Milliseconds(done - begin_transfer).count();
                ++samples;
                if (done - report_start >= std::chrono::seconds(5)) {
                    log("Background worker: %u samples, avg read %.3f ms, transfer %.3f ms", samples, read_ms / samples,
                        transfer_ms / samples);
                    samples = 0;
                    read_ms = transfer_ms = 0;
                    report_start = done;
                }
            } else if (++empty > 256) {
                throw std::runtime_error("no video samples");
            }
            if (flags & MF_SOURCE_READERF_ENDOFSTREAM) {
                if (!started)
                    throw std::runtime_error("empty video");
                if (wait(start + std::chrono::microseconds(std::max<LONGLONG>(end, 16000))))
                    return;
                PROPVARIANT zero{};
                zero.vt = VT_I8;
                check_hresult(video.reader->SetCurrentPosition(GUID_NULL, zero));
                started = false;
            }
        }
    }
};
Stream::Stream(const std::wstring& path) : state(std::make_shared<State>()) {
    if (kind(path) == Kind::Video) {
        reader = std::make_unique<transfer::Reader>();
        state->queue.enabled = true;
    }
    // The worker owns its state through the last blocking codec call. Never
    // wait on a decoder on scene changes or while resetting the D3D device.
    std::thread([s = state, path] {
        try {
            winrt::init_apartment();
            struct Apartment {
                ~Apartment() {
                    winrt::uninit_apartment();
                }
            } apartment;
            s->decode(path);
        } catch (const winrt::hresult_error& e) {
            log("Background: media error %08lx, keeping original", long(e.code()));
            s->failed = true;
        } catch (const std::exception& e) {
            log("Background: %s, keeping original", e.what());
            s->failed = true;
        } catch (...) {
            s->failed = true;
        }
    }).detach();
}
Stream::~Stream() {
    state->cancelled = true;
    state->queue.enabled = false;
    state->wake.notify_one();
}
bool Stream::take(Frame& frame) {
    std::lock_guard guard(state->mutex);
    if (!state->fresh)
        return false;
    std::swap(frame, state->latest);
    state->fresh = false;
    return true;
}
bool Stream::failed() const {
    return state->failed;
}

HRESULT Stream::advance(IDirect3DDevice9* device) {
    if (reader)
        return reader->advance(device, state->queue);
    return take(still) ? texture.upload(device, still) : S_FALSE;
}
IDirect3DTexture9* Stream::get() const {
    return reader ? reader->get() : texture.get();
}
bool Stream::shared() const {
    return reader && state->queue.enabled && reader->get();
}
HRESULT FrameUpload::upload(IDirect3DDevice9* device, const Frame& frame) {
    // Locking the texture sampled by StretchRect can drain the GPU queue even
    // with DISCARD. Write only system memory and queue the copy in draw order.
    // Rotate sources so the previous transfer can finish before we reuse one.
    if (!frame.width || !frame.height || frame.width > 1920 || frame.height > 1080 ||
        frame.pixels.size() != size_t(frame.width) * frame.height * 4)
        return E_INVALIDARG;
    if (frame.width != width || frame.height != height) {
        *this = {};
        width = frame.width;
        height = frame.height;
    }
    if (!display) {
        const auto hr = device->CreateTexture(width, height, 1, 0, D3DFMT_X8R8G8B8, D3DPOOL_DEFAULT, &display, nullptr);
        if (FAILED(hr))
            return hr;
    }
    auto& source = staging[next];
    if (!source) {
        const auto hr =
            device->CreateTexture(width, height, 1, 0, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &source, nullptr);
        if (FAILED(hr))
            return hr;
    }
    D3DLOCKED_RECT dst{};
    auto hr = source->LockRect(0, &dst, nullptr, 0);
    if (FAILED(hr))
        return hr;
    const auto stride = size_t(width) * 4;
    for (unsigned y = 0; y < height; ++y)
        memcpy(static_cast<BYTE*>(dst.pBits) + y * dst.Pitch, frame.pixels.data() + y * stride, stride);
    hr = source->UnlockRect(0);
    if (FAILED(hr))
        return hr;
    next = (next + 1) % staging.size();
    return device->UpdateTexture(source.Get(), display.Get());
}

namespace {
Detector detector;
Scene current = Scene::None;
std::unique_ptr<Stream> stream;
unsigned uploads = 0;
bool uploaded = false, previous_upload = false;
unsigned slow_current = 0, slow_next = 0, slow_other = 0;
double upload_total = 0, upload_max = 0;
bool displayed = false;
IDirect3DBaseTexture9* picture = nullptr;

void stop() {
    stream.reset();
    displayed = false;
    picture = nullptr;
}
template <class T> T field(uintptr_t va) {
    return *static_cast<T*>(at(va));
}
// The game draws a separate full-screen sprite over the movie on results
// and on songs with static art. Resolve just that asset using its own name
// table and texture handle, never a size match against arbitrary UI artwork.
IDirect3DBaseTexture9* scene_picture(Scene scene) {
    using namespace target::layout;
    const auto& p = target::get();
    const uint16_t* region = nullptr;
    if (scene == Scene::Gameplay) {
        region = field<const uint16_t*>(p.song_picture);
    } else if (scene == Scene::Result) {
        auto names = field<void*>(p.texture_names);
        if (!names)
            return nullptr;
        using Lookup = const uint8_t**(__fastcall*)(void*, const char*);
        auto record = reinterpret_cast<Lookup>(at(p.texture_lookup))(names, "COM_BACKALL00");
        if (!record || !*record)
            return nullptr;
        auto id = *reinterpret_cast<const uint64_t*>(*record + region_index);
        if (!id)
            return nullptr;
        region = static_cast<const uint16_t*>(at(p.texture_regions + id % region_count * region_stride));
    }
    if (!region || !*region || *region == 0xffff)
        return nullptr;
    auto handle = field<const uint8_t*>(p.texture_handles + *region * sizeof(void*));
    auto owner = handle ? *reinterpret_cast<const uint8_t* const*>(handle + texture_owner) : nullptr;
    return owner ? *reinterpret_cast<IDirect3DBaseTexture9* const*>(owner + texture_object) : nullptr;
}
} // namespace
void reset() {
    current = Scene::None;
    detector = {};
    stop();
}
void update() {
    const auto& p = target::get();
    const auto owner = field<const uint8_t*>(p.selection_owner);
    const int stage = owner ? *reinterpret_cast<const int*>(owner + target::layout::selection::stage) : 0;
    const bool attract = field<int>(p.attract_state) != 0;
    const int play = field<int>(p.play_sequence);
    const auto scene = detector.sample(attract, owner != nullptr, stage, play, field<unsigned>(p.play_frame),
                                       field<unsigned>(p.result_state), field<uint8_t>(p.play_panel) != 0, seconds());
    if (scene == current)
        return;
    stop();
    current = scene;
    if (scene == Scene::Gameplay)
        profile::gameplay();
    if (scene == Scene::None)
        return;
    const auto& paths = config.backgrounds;
    // Both guitar players share one background. Prefer P1 if both are playing.
    const bool second = !field<uint8_t>(p.player_active) && field<uint8_t>(p.player_active + 1);
    const auto level = field<unsigned>(p.chart_level + (second ? target::layout::chart_player_stride : 0));
    const bool rookie = field<uint8_t>(p.chart_rookie) != 0;
    const auto& path = scene == Scene::Songs      ? paths.songs
                       : scene == Scene::Gameplay ? paths.for_chart(level, rookie)
                                                  : paths.result;
    if (scene == Scene::Gameplay)
        log("Background: P%u chart %u rookie=%d override=%d", second ? 2u : 1u, level, rookie,
            &path != &paths.gameplay);
    if (path.empty())
        return;
    picture = scene_picture(scene);
    try {
        stream = std::make_unique<Stream>(path);
        log("Background: loading %s", scene == Scene::Songs      ? "song selection"
                                      : scene == Scene::Gameplay ? "gameplay"
                                                                 : "score result");
    } catch (...) {
        log("Background: could not start decoder, keeping original");
    }
}
IDirect3DBaseTexture9* substitute(IDirect3DBaseTexture9* original) {
    if (stream && stream->get() &&
        (original == picture ||
         (current == Scene::Gameplay && original == field<IDirect3DBaseTexture9*>(target::get().movie_texture))))
        return stream->get();
    return original;
}
void record_gap(double seconds) {
    // Classify each slow interval once, including deferred GPU work seen
    // on the callback immediately following an upload.
    if (config.refresh && seconds * config.refresh > 1.5) {
        if (uploaded)
            ++slow_current;
        else if (previous_upload)
            ++slow_next;
        else
            ++slow_other;
    }
    previous_upload = uploaded;
    uploaded = false;
}
void report_uploads() {
    if (uploads)
        log("Background: %u uploads, avg %.3f ms, max %.3f ms; gaps >1.5 refresh intervals: upload %u, next %u, other "
            "%u",
            uploads, upload_total * 1000 / uploads, upload_max * 1000, slow_current, slow_next, slow_other);
    uploads = 0;
    slow_current = slow_next = slow_other = 0;
    upload_total = upload_max = 0;
}
IDirect3DTexture9* replacement(IDirect3DDevice9* device) {
    if (!stream)
        return nullptr;
    if (stream->failed()) {
        log("Background: media unavailable or unsupported, keeping original");
        stop();
        return nullptr;
    }
    const double start = seconds();
    const HRESULT hr = stream->advance(device);
    if (hr == S_OK && profile::recording())
        profile::record("Video accepted", start, seconds());
    if (hr != S_FALSE) {
        if (FAILED(hr)) {
            log("Background: texture upload failed (%08lx), keeping original", hr);
            stop();
            return nullptr;
        }
        const double elapsed = seconds() - start;
        ++uploads;
        uploaded = true;
        upload_total += elapsed;
        upload_max = std::max(upload_max, elapsed);
        if (!displayed) {
            D3DSURFACE_DESC desc{};
            stream->get()->GetLevelDesc(0, &desc);
            log("Background: ready %u x %u (main, picture=%d, transfer=%s)", desc.Width, desc.Height,
                picture != nullptr, stream->shared() ? "shared GPU" : "staging");
        }
        displayed = true;
    }
    return stream->get();
}
} // namespace gd::backgrounds
