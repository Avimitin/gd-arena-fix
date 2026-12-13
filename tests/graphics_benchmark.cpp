// Manual D3D9Ex microbenchmarks. See docs/graphics-performance-audit.md.
#include "../src/backgrounds.h"
#include "../src/video_transfer.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <stdexcept>
#include <thread>

namespace {
using namespace gd::backgrounds;
using Microsoft::WRL::ComPtr;
using Clock = std::chrono::steady_clock;
using Surface = ComPtr<IDirect3DSurface9>;
using Texture = ComPtr<IDirect3DTexture9>;
constexpr unsigned width = 1920, height = 1080;

void check(HRESULT hr) {
    if (FAILED(hr)) {
        std::fprintf(stderr, "HRESULT %08lx\n", hr);
        throw std::runtime_error("D3D benchmark failed");
    }
}
double elapsed(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}
void report(const char* label, std::vector<double>& times) {
    if (times.empty())
        throw std::runtime_error("no samples");
    std::sort(times.begin(), times.end());
    std::printf("%-28s n=%4zu p50=%8.4f p95=%8.4f max=%8.4f ms\n", label, times.size(), times[(times.size() - 1) / 2],
                times[(times.size() * 95 - 1) / 100], times.back());
    std::fflush(stdout);
}

struct Bench {
    ComPtr<IDirect3D9Ex> api;
    ComPtr<IDirect3DDevice9Ex> d;
    ComPtr<IDirect3DQuery9> fence;
    Surface target, source;
    explicit Bench(HWND window) {
        check(Direct3DCreate9Ex(D3D_SDK_VERSION, &api));
        D3DADAPTER_IDENTIFIER9 adapter{};
        check(api->GetAdapterIdentifier(0, 0, &adapter));
        std::printf("%s, 1920x1080, hidden, immediate\n", adapter.Description);
        D3DPRESENT_PARAMETERS pp{};
        pp.Windowed = TRUE;
        pp.hDeviceWindow = window;
        pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
        pp.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
        pp.BackBufferWidth = width;
        pp.BackBufferHeight = height;
        pp.BackBufferFormat = D3DFMT_X8R8G8B8;
        check(api->CreateDeviceEx(0, D3DDEVTYPE_HAL, window, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, nullptr, &d));
        check(d->CreateQuery(D3DQUERYTYPE_EVENT, &fence));
        check(d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &target));
        check(
            d->CreateRenderTarget(width, height, pp.BackBufferFormat, D3DMULTISAMPLE_NONE, 0, FALSE, &source, nullptr));
        // Avoid a flat, fast-clear-compressed source in the copy measurements.
        Surface cpu;
        check(d->CreateOffscreenPlainSurface(width, height, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &cpu, nullptr));
        D3DLOCKED_RECT lock{};
        check(cpu->LockRect(&lock, nullptr, 0));
        unsigned seed = 17;
        for (unsigned y = 0; y < height; ++y) {
            auto row = reinterpret_cast<unsigned*>(static_cast<BYTE*>(lock.pBits) + y * lock.Pitch);
            for (unsigned x = 0; x < width; ++x)
                row[x] = (seed = seed * 1664525u + 1013904223u);
        }
        check(cpu->UnlockRect());
        check(d->UpdateSurface(cpu.Get(), nullptr, source.Get(), nullptr));
    }
    void drain() {
        check(fence->Issue(D3DISSUE_END));
        const auto start = Clock::now();
        HRESULT hr;
        while ((hr = fence->GetData(nullptr, 0, D3DGETDATA_FLUSH)) == S_FALSE) {
            if (elapsed(start) > 5000)
                throw std::runtime_error("GPU timeout");
            SwitchToThread();
        }
        check(hr);
    }
    template <class F> void batches(const char* label, int count, F work) {
        std::vector<double> times;
        drain();
        for (int i = -5; i < 50; ++i) {
            const auto start = Clock::now();
            for (int j = 0; j < count; ++j)
                work();
            drain();
            if (i >= 0)
                times.push_back(elapsed(start) / count);
        }
        report(label, times);
    }
    void primitives() {
        auto copy = [&] { check(d->StretchRect(source.Get(), nullptr, target.Get(), nullptr, D3DTEXF_LINEAR)); };
        auto clear_copy = [&] {
            check(d->ColorFill(target.Get(), nullptr, 0xff000000));
            copy();
        };
        // Repeated identical commands can be coalesced. Also time isolated
        // operations with a completion fence after each destination.
        batches("clear + copy, fenced", 1, clear_copy);
        batches("copy, fenced", 1, copy);
        batches("full clear + copy", 32, clear_copy);
        batches("full copy", 32, copy);
        Surface cpu;
        check(d->CreateOffscreenPlainSurface(width, height, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &cpu, nullptr));
        batches("copy + readback + upload", 4, [&] {
            copy();
            check(d->GetRenderTargetData(target.Get(), cpu.Get()));
            check(d->UpdateSurface(cpu.Get(), nullptr, source.Get(), nullptr));
        });
        batches("focus (12 fills)", 32, [&] {
            RECT r{200, 200, 560, 372};
            for (LONG t : {7, 5, 2}) {
                const auto [l, y, b, h] = r;
                for (auto edge : {RECT{l, y, b, y + t}, RECT{l, h - t, b, h}, RECT{l, y + t, l + t, h - t},
                                  RECT{b - t, y + t, b, h - t}})
                    check(d->ColorFill(target.Get(), &edge, 0xff000000u + unsigned(t)));
                InflateRect(&r, -t, -t);
            }
        });
        batches("create state + apply", 128, [&] {
            ComPtr<IDirect3DStateBlock9> state;
            check(d->CreateStateBlock(D3DSBT_ALL, &state));
            check(state->Apply());
        });
        ComPtr<IDirect3DStateBlock9> state;
        check(d->CreateStateBlock(D3DSBT_ALL, &state));
        batches("capture state + apply", 128, [&] {
            check(state->Capture());
            check(state->Apply());
        });
    }

    enum class Method { Legacy, Staged, Prefilled };
    void uploads(Method method, int copies) {
        Frame frame{width, height, std::vector<uint8_t>(width * height * 4, 127)};
        FrameUpload upload;
        Texture alternate, sources[3];
        if (method == Method::Staged)
            check(upload.upload(d.Get(), frame));
        else {
            check(d->CreateTexture(width, height, 1, method == Method::Legacy ? D3DUSAGE_DYNAMIC : 0, D3DFMT_X8R8G8B8,
                                   D3DPOOL_DEFAULT, &alternate, nullptr));
            if (method == Method::Prefilled) {
                for (auto& s : sources) {
                    check(d->CreateTexture(width, height, 1, 0, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &s, nullptr));
                    D3DLOCKED_RECT lock{};
                    check(s->LockRect(0, &lock, nullptr, 0));
                    for (unsigned row = 0; row < height; ++row)
                        memset(static_cast<BYTE*>(lock.pBits) + row * lock.Pitch, 127, width * 4);
                    check(s->UnlockRect(0));
                }
            }
        }
        auto texture = upload.get() ? upload.get() : alternate.Get();
        Surface surface;
        check(texture->GetSurfaceLevel(0, &surface));
        std::vector<double> times;
        Clock::time_point begin;
        for (int i = -12; i < 200; ++i) {
            if (i == 0) {
                drain();
                begin = Clock::now();
            }
            check(d->SetTexture(0, texture));
            frame.pixels.front()++;
            const auto start = Clock::now();
            if (method == Method::Staged) {
                check(upload.upload(d.Get(), frame));
            } else if (method == Method::Prefilled) {
                auto& s = sources[(i + 12) % 3];
                check(s->AddDirtyRect(nullptr));
                check(d->UpdateTexture(s.Get(), texture));
            } else {
                D3DLOCKED_RECT lock{};
                check(texture->LockRect(0, &lock, nullptr, D3DLOCK_DISCARD));
                for (unsigned row = 0; row < height; ++row)
                    memcpy(static_cast<BYTE*>(lock.pBits) + row * lock.Pitch, frame.pixels.data() + row * width * 4,
                           width * 4);
                check(texture->UnlockRect(0));
            }
            if (i >= 0)
                times.push_back(elapsed(start));
            for (int j = 0; j < copies; ++j)
                check(d->StretchRect(surface.Get(), nullptr, target.Get(), nullptr, D3DTEXF_LINEAR));
            if ((i + 1) % 4 == 0)
                check(d->PresentEx(nullptr, nullptr, nullptr, nullptr, 0));
        }
        drain();
        std::printf("%d copies per upload, %.4f ms/iteration incl. GPU drain\n", copies, elapsed(begin) / times.size());
        report(method == Method::Staged   ? "FrameUpload"
               : method == Method::Legacy ? "dynamic discard"
                                          : "prefilled submission",
               times);
        check(d->SetTexture(0, nullptr));
    }
    void verify_exchange() {
        transfer::Queue queue;
        transfer::Writer writer;
        transfer::Reader reader;
        queue.enabled = true;
        writer.open(queue, 64, 32, {0, 0, 64, 32}, false, true);
        Surface cpu;
        check(d->CreateOffscreenPlainSurface(64, 32, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &cpu, nullptr));
        const D3D11_TEXTURE2D_DESC desc{
            64, 32, 1, 1, DXGI_FORMAT_NV12, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_DECODER};
        std::vector<BYTE> pixels(64 * 32 * 3 / 2, 128);
        for (unsigned i = 1; i <= 12; ++i) {
            // Publish two gray levels before each poll. Chroma stays neutral.
            for (unsigned n : {2 * i - 1, 2 * i}) {
                std::fill_n(pixels.begin(), 64 * 32, BYTE(n * 10));
                ComPtr<ID3D11Texture2D> input;
                D3D11_SUBRESOURCE_DATA data{pixels.data(), 64, 0};
                check(writer.decoder_device()->CreateTexture2D(&desc, &data, &input));
                writer.send(queue, input.Get(), 0);
            }
            if (reader.advance(d.Get(), queue) != S_OK)
                throw std::runtime_error("missing shared frame");
            Surface s;
            check(reader.get()->GetSurfaceLevel(0, &s));
            check(d->GetRenderTargetData(s.Get(), cpu.Get()));
            D3DLOCKED_RECT lock{};
            check(cpu->LockRect(&lock, nullptr, D3DLOCK_READONLY));
            const auto color = *static_cast<BYTE*>(lock.pBits);
            check(cpu->UnlockRect());
            drain();
            if (abs(int(color) - 20 * int(i)) > 2 || reader.advance(d.Get(), queue) != S_FALSE)
                throw std::runtime_error("stale or repeated shared frame");
        }
        std::puts("PASS: shared textures deliver the newest complete frame across repeated reuse");
    }
    // A one-frame clip loops through the same decoder path while providing
    // a deterministic reference even if the renderer misses a timestamp.
    void verify_loop(const wchar_t* file) {
        Frame frame;
        Surface readable;
        for (int pass = 0; pass < 3; ++pass) {
            Stream stream(file);
            const auto start = Clock::now();
            for (int i = 0; i < 10;) {
                if (stream.failed() || elapsed(start) > 5000)
                    throw std::runtime_error("loop frame unavailable");
                const auto hr = stream.advance(d.Get());
                check(hr);
                if (hr == S_FALSE) {
                    Sleep(1);
                    continue;
                }
                if (!stream.shared())
                    throw std::runtime_error("shared texture path unavailable");
                Surface s;
                check(stream.get()->GetSurfaceLevel(0, &s));
                const bool reference = !readable;
                if (reference) {
                    D3DSURFACE_DESC info{};
                    check(s->GetDesc(&info));
                    frame.width = info.Width;
                    frame.height = info.Height;
                    frame.pixels.resize(size_t(info.Width) * info.Height * 4);
                    check(d->CreateOffscreenPlainSurface(info.Width, info.Height, info.Format, D3DPOOL_SYSTEMMEM,
                                                         &readable, nullptr));
                }
                check(d->GetRenderTargetData(s.Get(), readable.Get()));
                D3DLOCKED_RECT lock{};
                check(readable->LockRect(&lock, nullptr, D3DLOCK_READONLY));
                bool match = true;
                for (unsigned y = 0; y < frame.height && match; ++y) {
                    const auto row = static_cast<BYTE*>(lock.pBits) + y * lock.Pitch;
                    auto expected = frame.pixels.data() + y * frame.width * 4;
                    if (reference)
                        memcpy(expected, row, frame.width * 4);
                    else
                        match = memcmp(row, expected, frame.width * 4) == 0;
                }
                check(readable->UnlockRect());
                if (!match)
                    throw std::runtime_error("video RGB mismatch");
                ++i;
            }
        }
        std::printf("PASS: 30 video readbacks and three stream teardowns at %ux%u\n", frame.width, frame.height);
    }
    void playback(const wchar_t* file) {
        Stream stream(file);
        std::vector<double> times;
        auto begin = Clock::now();
        int presents = 0;
        while (elapsed(begin) < 5000) {
            if (stream.failed())
                throw std::runtime_error("media decode failed");
            const auto start = Clock::now();
            const HRESULT hr = stream.advance(d.Get());
            check(hr);
            if (hr == S_OK) {
                times.push_back(elapsed(start));
                if (gd::profile::recording())
                    gd::profile::record("Video accepted", gd::seconds() - times.back() / 1000, gd::seconds());
            }
            if (auto texture = stream.get()) {
                gd::profile::Scope span{"Main movie copy"};
                Surface surface;
                check(texture->GetSurfaceLevel(0, &surface));
                check(d->StretchRect(surface.Get(), nullptr, target.Get(), nullptr, D3DTEXF_LINEAR));
            }
            {
                gd::profile::Scope span{"Present"};
                check(d->PresentEx(nullptr, nullptr, nullptr, nullptr, 0));
            }
            if (gd::profile::recording())
                gd::profile::presented(gd::seconds());
            ++presents;
            std::this_thread::sleep_until(begin + std::chrono::nanoseconds(1000000000LL * presents / 144));
        }
        drain();
        std::printf("%d synthetic presents in 5 s\n", presents);
        report(stream.shared() ? "DXVA shared GPU" : "still image", times);
    }
};
} // namespace

int wmain(int argc, wchar_t** argv) {
    HWND window = CreateWindowExW(0, L"STATIC", L"benchmark", WS_POPUP, 0, 0, 128, 128, nullptr, nullptr,
                                  GetModuleHandleW(nullptr), nullptr);
    if (!window)
        return 1;
    try {
        Bench bench(window);
        if (argc == 3 && !wcscmp(argv[1], L"--profile-video")) {
            gd::config.refresh = 144;
            gd::profile::arm(L"benchmark.ini", 4000);
            if (gd::profile::mode.load() != gd::profile::Mode::Armed)
                throw std::runtime_error("create an empty benchmark.profile-once in the working directory");
            gd::profile::gameplay();
            bench.playback(argv[2]);
        } else if (argc == 3 && !wcscmp(argv[1], L"--verify-loop")) {
            bench.verify_exchange();
            bench.verify_loop(argv[2]);
        } else {
            bench.primitives();
            for (int copies : {1, 90}) {
                bench.uploads(Bench::Method::Legacy, copies);
                bench.uploads(Bench::Method::Staged, copies);
                bench.uploads(Bench::Method::Prefilled, copies);
            }
            for (int i = 1; i < argc; ++i) {
                bench.playback(argv[i]);
            }
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        DestroyWindow(window);
        return 1;
    }
    DestroyWindow(window);
}
