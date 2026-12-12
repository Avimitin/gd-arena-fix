#include "backgrounds.h"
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

struct Video {
    MediaSession session;
    ComPtr<IMFSourceReader> reader;
    UINT32 width{}, height{};
    LONG stride{};
    static constexpr DWORD stream = DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
    explicit Video(const wchar_t* file) {
        ComPtr<IMFAttributes> options;
        check_hresult(MFCreateAttributes(&options, 1));
        check_hresult(options->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE));
        check_hresult(MFCreateSourceReaderFromURL(file, options.Get(), &reader));
        check_hresult(reader->SetStreamSelection(DWORD(MF_SOURCE_READER_ALL_STREAMS), FALSE));
        check_hresult(reader->SetStreamSelection(stream, TRUE));
        ComPtr<IMFMediaType> output;
        check_hresult(MFCreateMediaType(&output));
        check_hresult(output->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
        check_hresult(output->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32));
        check_hresult(reader->SetCurrentMediaType(stream, nullptr, output.Get()));
        format();
    }
    void format() {
        ComPtr<IMFMediaType> type;
        check_hresult(reader->GetCurrentMediaType(stream, &type));
        GUID subtype{};
        check_hresult(type->GetGUID(MF_MT_SUBTYPE, &subtype));
        check_hresult(MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &width, &height));
        if (subtype != MFVideoFormat_RGB32 || width > 4096 || height > 4096 || uint64_t(width) * height > 4096 * 2160)
            throw std::runtime_error("unsupported video format");
        stride = LONG(MFGetAttributeUINT32(type.Get(), MF_MT_DEFAULT_STRIDE, UINT32(-LONG(width * 4))));
    }
    void copy(IMFSample* sample, Frame& frame) {
        const Crop crop(width, height);
        crop.resize(frame);
        ComPtr<IMFMediaBuffer> buf;
        check_hresult(sample->ConvertToContiguousBuffer(&buf));
        ComPtr<IMF2DBuffer> plane;
        BYTE* row{};
        LONG pitch = stride;
        DWORD bytes{};
        if (SUCCEEDED(buf.As(&plane))) {
            check_hresult(plane->Lock2D(&row, &pitch));
        } else {
            check_hresult(buf->Lock(&row, nullptr, &bytes));
        }
        struct Unlock {
            IMF2DBuffer* plane;
            IMFMediaBuffer* buf;
            ~Unlock() {
                if (plane)
                    plane->Unlock2D();
                else
                    buf->Unlock();
            }
        } unlock{plane.Get(), buf.Get()};
        auto step = std::abs(int64_t(pitch));
        if (step < width * 4 || (!plane && (height - 1) * step + width * 4 > bytes))
            throw std::runtime_error("invalid video stride");
        if (!plane && pitch < 0)
            row += (height - 1) * step;
        row += int64_t(crop.y) * pitch + crop.x * 4;
        for (unsigned y = 0; y < frame.height; ++y) {
            const auto src = row + int64_t(y * crop.height / frame.height) * pitch;
            auto dst = frame.pixels.data() + y * frame.width * 4;
            if (crop.width == frame.width)
                memcpy(dst, src, frame.width * 4);
            else
                for (unsigned x = 0; x < frame.width; ++x)
                    memcpy(dst + x * 4, src + (x * crop.width / frame.width) * 4, 4);
        }
    }
};
} // namespace

struct Stream::State {
    std::mutex mutex;
    std::condition_variable wake;
    std::atomic_bool cancelled{}, failed{};
    bool fresh = false;
    Frame latest;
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
        while (!cancelled) {
            ComPtr<IMFSample> sample;
            DWORD flags{};
            LONGLONG stamp{};
            check_hresult(video.reader->ReadSample(Video::stream, 0, nullptr, &flags, &stamp, &sample));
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
                video.copy(sample.Get(), frame);
                publish(frame);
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
        } catch (...) {
            s->failed = true;
        }
    }).detach();
}
Stream::~Stream() {
    state->cancelled = true;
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

namespace {
Detector detector;
Scene current = Scene::None;
std::unique_ptr<Stream> stream;
Microsoft::WRL::ComPtr<IDirect3DTexture9> texture;
Frame frame;
bool displayed = false;

void stop() {
    stream.reset();
    texture.Reset();
    frame = {};
    displayed = false;
}
template <class T> T field(uintptr_t va) {
    return *static_cast<T*>(at(va));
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
    if (scene == Scene::None)
        return;
    const auto& path = scene == Scene::Songs      ? config.backgrounds.songs
                       : scene == Scene::Gameplay ? config.backgrounds.gameplay
                                                  : config.backgrounds.result;
    if (path.empty())
        return;
    try {
        stream = std::make_unique<Stream>(path);
        log("Background: loading %s", scene == Scene::Songs      ? "song selection"
                                      : scene == Scene::Gameplay ? "gameplay"
                                                                 : "score result");
    } catch (...) {
        log("Background: could not start decoder, keeping original");
    }
}
IDirect3DBaseTexture9* substitute(IDirect3DDevice9* device, IDirect3DBaseTexture9* original) {
    if (!stream)
        return original;
    if (stream->failed()) {
        log("Background: media unavailable or unsupported, keeping original");
        stop();
        return original;
    }
    if (stream->take(frame)) {
        // The native movie UVs put the main view in the central 1920 of
        // 3302 pixels in menus. Song movies sample the full texture.
        // The render targets and the game's movie remain owned
        // by the game. Preserve its format and update only on new samples.
        const unsigned pad = current == Scene::Gameplay ? 0 : MulDiv(frame.width, 691, 1920);
        const unsigned width = frame.width + 2 * pad;
        D3DSURFACE_DESC desc{};
        if (texture && (FAILED(texture->GetLevelDesc(0, &desc)) || desc.Width != width || desc.Height != frame.height))
            texture.Reset();
        if (!texture && FAILED(device->CreateTexture(width, frame.height, 1, D3DUSAGE_DYNAMIC, D3DFMT_X8R8G8B8,
                                                     D3DPOOL_DEFAULT, &texture, nullptr))) {
            log("Background: could not allocate texture, keeping original");
            stop();
            return original;
        }
        D3DLOCKED_RECT dst{};
        if (FAILED(texture->LockRect(0, &dst, nullptr, D3DLOCK_DISCARD))) {
            log("Background: texture lock failed, keeping original");
            stop();
            return original;
        }
        for (unsigned y = 0; y < frame.height; y++) {
            auto row = static_cast<BYTE*>(dst.pBits) + y * dst.Pitch;
            memset(row, 0, pad * 4);
            memcpy(row + pad * 4, frame.pixels.data() + y * frame.width * 4, frame.width * 4);
            memset(row + (pad + frame.width) * 4, 0, pad * 4);
        }
        if (FAILED(texture->UnlockRect(0))) {
            log("Background: texture upload failed, keeping original");
            stop();
            return original;
        }
        if (!displayed)
            log("Background: showing %u x %u", frame.width, frame.height);
        displayed = true;
    }
    return texture ? texture.Get() : original;
}
} // namespace gd::backgrounds
