#pragma once
#include "backgrounds.h"
#include "frame_profile.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <d3d11.h>
#include <d3d10.h>
#include <thread>
#include <winrt/base.h>

namespace gd::backgrounds::transfer {
using Microsoft::WRL::ComPtr;
using winrt::check_hresult;

struct Queue {
    static constexpr int count = 3;
    std::atomic_bool enabled{false}, available[count]{true, true, true};
    std::atomic<int> ready{-1};
    ComPtr<ID3D11Texture2D> textures[count];
    HANDLE handles[count]{};
    unsigned width{}, height{};
};
inline constexpr auto decoder_surface = [](const D3D11_TEXTURE2D_DESC& d, UINT slice, UINT w, UINT h) {
    return d.Format == DXGI_FORMAT_NV12 && (d.BindFlags & D3D11_BIND_DECODER) && d.Usage == D3D11_USAGE_DEFAULT &&
           !d.CPUAccessFlags && d.MipLevels == 1 && slice < d.ArraySize && d.Width >= w && d.Height >= h;
};
class Writer {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11Query> complete;
    ComPtr<ID3D11VideoDevice> video;
    ComPtr<ID3D11VideoContext> commands;
    ComPtr<ID3D11VideoProcessorEnumerator> formats;
    ComPtr<ID3D11VideoProcessor> processor;
    ComPtr<ID3D11VideoProcessorOutputView> outputs[Queue::count];
    ComPtr<ID3D11Texture2D> cached_tex;
    std::array<ComPtr<ID3D11VideoProcessorInputView>, 32> cached_inputs{};
    HANDLE poll_timer = nullptr;
    unsigned index = 0;

  public:
    Writer() {
        check_hresult(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                        D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT, nullptr,
                                        0, D3D11_SDK_VERSION, &device, nullptr, &context));
        ComPtr<ID3D10Multithread> mt;
        check_hresult(context.As(&mt)), mt->SetMultithreadProtected(TRUE);
        check_hresult(device.As(&video)), check_hresult(context.As(&commands));
        D3D11_QUERY_DESC q{D3D11_QUERY_EVENT, 0};
        check_hresult(device->CreateQuery(&q, &complete));
        poll_timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    }
    ~Writer() {
        (void)(poll_timer && CloseHandle(poll_timer));
    }
    Writer(const Writer&) = delete;
    Writer& operator=(const Writer&) = delete;
    ID3D11Device* decoder_device() const {
        return device.Get();
    }
    void require_decoder(const GUID& prof, UINT w, UINT h) {
        D3D11_VIDEO_DECODER_DESC d{prof, w, h, DXGI_FORMAT_NV12};
        UINT cnt{};
        check_hresult(video->GetVideoDecoderConfigCount(&d, &cnt));
        (void)(!cnt && (throw std::runtime_error("no compatible GPU video decoder"), 0));
    }
    void open(Queue& q, unsigned w, unsigned h, RECT src, bool bt709, bool full) {
        q.width = std::min(1920u, unsigned(src.right - src.left)),
        q.height = std::min(1080u, unsigned(src.bottom - src.top));
        D3D11_VIDEO_PROCESSOR_CONTENT_DESC c{
            D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE, {30, 1}, w, h, {30, 1}, q.width, q.height,
            D3D11_VIDEO_USAGE_PLAYBACK_NORMAL};
        check_hresult(video->CreateVideoProcessorEnumerator(&c, &formats)),
            check_hresult(video->CreateVideoProcessor(formats.Get(), 0, &processor));
        commands->VideoProcessorSetStreamFrameFormat(processor.Get(), 0, c.InputFrameFormat),
            commands->VideoProcessorSetStreamSourceRect(processor.Get(), 0, TRUE, &src),
            commands->VideoProcessorSetStreamAutoProcessingMode(processor.Get(), 0, FALSE);
        D3D11_VIDEO_PROCESSOR_COLOR_SPACE cs{.YCbCr_Matrix = bt709,
                                             .Nominal_Range =
                                                 unsigned(full ? D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_0_255
                                                               : D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235)};
        commands->VideoProcessorSetStreamColorSpace(processor.Get(), 0, &cs);
        const D3D11_TEXTURE2D_DESC td{.Width = q.width,
                                      .Height = q.height,
                                      .MipLevels = 1,
                                      .ArraySize = 1,
                                      .Format = DXGI_FORMAT_B8G8R8X8_UNORM,
                                      .SampleDesc = {1, 0},
                                      .BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE,
                                      .MiscFlags = D3D11_RESOURCE_MISC_SHARED};
        D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC vd{.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D};
        for (int i = 0; i < Queue::count; ++i) {
            ComPtr<IDXGIResource> res;
            check_hresult(device->CreateTexture2D(&td, nullptr, &q.textures[i])),
                check_hresult(
                    video->CreateVideoProcessorOutputView(q.textures[i].Get(), formats.Get(), &vd, &outputs[i])),
                check_hresult(q.textures[i].As(&res)), check_hresult(res->GetSharedHandle(&q.handles[i]));
        }
    }
    int convert(Queue& q, ID3D11Texture2D* tex, UINT slice) {
        int slot = 0;
        while (slot < Queue::count && !q.available[slot].exchange(false))
            ++slot;
        if (slot == Queue::count)
            return -1;
        {
            profile::Scope span{"GPU video processing"};
            ComPtr<ID3D11VideoProcessorInputView> tmp;
            D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC vd{.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D,
                                                     .Texture2D = {0, slice}};
            auto& dst = slice < cached_inputs.size()
                            ? ((cached_tex.Get() != tex ? (cached_inputs = {}, cached_tex = tex) : cached_tex),
                               cached_inputs[slice])
                            : tmp;
            (void)(!dst && (check_hresult(video->CreateVideoProcessorInputView(tex, formats.Get(), &vd, &dst)), 1));
            D3D11_VIDEO_PROCESSOR_STREAM s{.Enable = TRUE, .pInputSurface = dst.Get()};
            check_hresult(commands->VideoProcessorBlt(processor.Get(), outputs[slot].Get(), index++, 1, &s));
            context->End(complete.Get()), context->Flush();
        }
        profile::Scope waiting{"Wait for GPU copy"};
        const auto t0 = GetTickCount64();
        HRESULT hr;
        for (BOOL done = FALSE; (hr = context->GetData(complete.Get(), &done, sizeof(done), 0)) == S_FALSE;) {
            if (!q.enabled)
                return q.available[slot] = true, -1;
            (void)(GetTickCount64() - t0 > 1000 &&
                   (q.available[slot] = true, throw winrt::hresult_error(HRESULT_FROM_WIN32(ERROR_TIMEOUT)), 0));
            LARGE_INTEGER due{.QuadPart = -2500};
            (poll_timer && SetWaitableTimer(poll_timer, &due, 0, nullptr, nullptr, FALSE))
                ? (void)WaitForSingleObject(poll_timer, 1)
                : std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return (void)(FAILED(hr) && (q.available[slot] = true, check_hresult(hr), 0)), slot;
    }
    static void publish(Queue& q, int slot) {
        if (slot >= 0)
            if (const int old = q.ready.exchange(slot); old >= 0)
                q.available[old] = true;
    }
    void send(Queue& q, ID3D11Texture2D* tex, UINT slice) {
        publish(q, convert(q, tex, slice));
    }
};
class Reader {
    ComPtr<IDirect3DTexture9> views[Queue::count];
    ComPtr<IDirect3DSurface9> surfaces[Queue::count];
    ComPtr<IDirect3DQuery9> consumed[Queue::count];
    ULONGLONG pending[Queue::count]{};
    int current = -1;

  public:
    HRESULT advance(IDirect3DDevice9* dev, Queue& q) {
        for (int i = 0; i < Queue::count; ++i)
            if (pending[i]) {
                const auto hr = consumed[i]->GetData(nullptr, 0, 0);
                if (FAILED(hr) || (hr != S_OK && GetTickCount64() - pending[i] > 1000))
                    return FAILED(hr) ? hr : D3DERR_DEVICELOST;
                (void)(hr == S_OK && (pending[i] = 0, q.available[i] = true));
            }
        const int next = q.ready.exchange(-1);
        if (next < 0)
            return S_FALSE;
        HANDLE h = q.handles[next];
        HRESULT hr = S_OK;
        if (!views[next] && (FAILED(hr = dev->CreateTexture(q.width, q.height, 1, D3DUSAGE_RENDERTARGET,
                                                            D3DFMT_X8R8G8B8, D3DPOOL_DEFAULT, &views[next], &h)) ||
                             FAILED(hr = views[next]->GetSurfaceLevel(0, &surfaces[next])) ||
                             FAILED(hr = dev->CreateQuery(D3DQUERYTYPE_EVENT, &consumed[next]))))
            return hr;
        if (current >= 0 && FAILED(hr = consumed[current]->Issue(D3DISSUE_END)))
            return hr;
        return (void)(current >= 0 && (pending[current] = GetTickCount64())), current = next, S_OK;
    }
    IDirect3DTexture9* get() const {
        return current < 0 ? nullptr : views[current].Get();
    }
    IDirect3DSurface9* surface() const {
        return current < 0 ? nullptr : surfaces[current].Get();
    }
};
} // namespace gd::backgrounds::transfer
