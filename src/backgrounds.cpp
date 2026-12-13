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
IDirect3DBaseTexture9* picture = nullptr;

void stop() {
    stream.reset();
    texture.Reset();
    frame = {};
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
    if (texture && (original == picture || (current == Scene::Gameplay &&
                                            original == field<IDirect3DBaseTexture9*>(target::get().movie_texture))))
        return texture.Get();
    return original;
}
IDirect3DTexture9* replacement(IDirect3DDevice9* device) {
    if (!stream)
        return nullptr;
    if (stream->failed()) {
        log("Background: media unavailable or unsupported, keeping original");
        stop();
        return nullptr;
    }
    if (stream->take(frame)) {
        const unsigned width = frame.width;
        D3DSURFACE_DESC desc{};
        if (texture && (FAILED(texture->GetLevelDesc(0, &desc)) || desc.Width != width || desc.Height != frame.height))
            texture.Reset();
        if (!texture && FAILED(device->CreateTexture(width, frame.height, 1, D3DUSAGE_DYNAMIC, D3DFMT_X8R8G8B8,
                                                     D3DPOOL_DEFAULT, &texture, nullptr))) {
            log("Background: could not allocate texture, keeping original");
            stop();
            return nullptr;
        }
        D3DLOCKED_RECT dst{};
        if (FAILED(texture->LockRect(0, &dst, nullptr, D3DLOCK_DISCARD))) {
            log("Background: texture lock failed, keeping original");
            stop();
            return nullptr;
        }
        for (unsigned y = 0; y < frame.height; y++) {
            auto row = static_cast<BYTE*>(dst.pBits) + y * dst.Pitch;
            memcpy(row, frame.pixels.data() + y * width * 4, width * 4);
        }
        if (FAILED(texture->UnlockRect(0))) {
            log("Background: texture upload failed, keeping original");
            stop();
            return nullptr;
        }
        if (!displayed)
            log("Background: ready %u x %u (main, picture=%d)", frame.width, frame.height, picture != nullptr);
        displayed = true;
    }
    return texture.Get();
}
} // namespace gd::backgrounds
