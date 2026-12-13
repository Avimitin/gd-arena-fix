#pragma once
#include "backgrounds.h"
#include "frame_profile.h"
#include <d3d11.h>
#include <d3d10.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>
#include <winrt/base.h>

namespace gd::backgrounds::transfer {
using Microsoft::WRL::ComPtr;
using winrt::check_hresult;

// Each slot is either free, being written, ready, displayed, or waiting
// for the game's final read. Only a completed GPU operation changes owner.
struct Queue {
    static constexpr int count = 3;
    std::atomic_bool enabled{false};
    std::atomic<int> ready{-1};
    std::atomic_bool available[count]{true, true, true};
    // Keep the allocations alive while the render thread opens the handles.
    ComPtr<ID3D11Texture2D> textures[count];
    HANDLE handles[count]{};
    unsigned width{}, height{};
};

// A device manager alone can also supply ordinary GPU-backed buffers.
// Accept only decoder outputs. Reject system memory and uploaded RGB frames.
inline bool decoder_surface(const D3D11_TEXTURE2D_DESC& desc, UINT slice, UINT width, UINT height) {
    return desc.Format == DXGI_FORMAT_NV12 && (desc.BindFlags & D3D11_BIND_DECODER) &&
           desc.Usage == D3D11_USAGE_DEFAULT && !desc.CPUAccessFlags && desc.MipLevels == 1 && slice < desc.ArraySize &&
           desc.Width >= width && desc.Height >= height;
}

// The MF decoder and the video processor use one hardware device. D3D9Ex
// imports only the finished BGRA textures, never decoder-owned surfaces.
class Writer {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11Query> complete;
    ComPtr<ID3D11VideoDevice> video;
    ComPtr<ID3D11VideoContext> commands;
    ComPtr<ID3D11VideoProcessorEnumerator> formats;
    ComPtr<ID3D11VideoProcessor> processor;
    ComPtr<ID3D11VideoProcessorOutputView> outputs[Queue::count];
    unsigned index = 0;

  public:
    Writer() {
        check_hresult(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                        D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT, nullptr,
                                        0, D3D11_SDK_VERSION, &device, nullptr, &context));
        // Media Foundation can submit decode work on its own threads.
        ComPtr<ID3D10Multithread> protection;
        check_hresult(context.As(&protection));
        protection->SetMultithreadProtected(TRUE);
        check_hresult(device.As(&video));
        check_hresult(context.As(&commands));
        D3D11_QUERY_DESC query{D3D11_QUERY_EVENT, 0};
        check_hresult(device->CreateQuery(&query, &complete));
    }
    ID3D11Device* decoder_device() const {
        return device.Get();
    }
    void require_decoder(const GUID& profile, UINT width, UINT height) {
        D3D11_VIDEO_DECODER_DESC desc{profile, width, height, DXGI_FORMAT_NV12};
        UINT count{};
        check_hresult(video->GetVideoDecoderConfigCount(&desc, &count));
        if (!count)
            throw std::runtime_error("no compatible GPU video decoder");
    }

    void open(Queue& q, unsigned width, unsigned height, RECT source, bool bt709, bool full_range) {
        D3D11_VIDEO_PROCESSOR_CONTENT_DESC content{};
        content.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
        content.InputWidth = width;
        content.InputHeight = height;
        content.InputFrameRate = content.OutputFrameRate = {30, 1};
        content.OutputWidth = q.width = std::min(1920u, unsigned(source.right - source.left));
        content.OutputHeight = q.height = std::min(1080u, unsigned(source.bottom - source.top));
        content.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
        check_hresult(video->CreateVideoProcessorEnumerator(&content, &formats));
        check_hresult(video->CreateVideoProcessor(formats.Get(), 0, &processor));
        commands->VideoProcessorSetStreamFrameFormat(processor.Get(), 0, content.InputFrameFormat);
        commands->VideoProcessorSetStreamSourceRect(processor.Get(), 0, TRUE, &source);
        commands->VideoProcessorSetStreamAutoProcessingMode(processor.Get(), 0, FALSE);
        D3D11_VIDEO_PROCESSOR_COLOR_SPACE color{};
        color.YCbCr_Matrix = bt709;
        color.Nominal_Range =
            full_range ? D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_0_255 : D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235;
        commands->VideoProcessorSetStreamColorSpace(processor.Get(), 0, &color);
        const D3D11_TEXTURE2D_DESC desc{q.width,
                                        q.height,
                                        1,
                                        1,
                                        DXGI_FORMAT_B8G8R8X8_UNORM,
                                        {1, 0},
                                        D3D11_USAGE_DEFAULT,
                                        D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE,
                                        0,
                                        D3D11_RESOURCE_MISC_SHARED};
        D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC view{};
        view.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
        for (int i = 0; i < Queue::count; ++i) {
            check_hresult(device->CreateTexture2D(&desc, nullptr, &q.textures[i]));
            check_hresult(
                video->CreateVideoProcessorOutputView(q.textures[i].Get(), formats.Get(), &view, &outputs[i]));
            ComPtr<IDXGIResource> resource;
            check_hresult(q.textures[i].As(&resource));
            check_hresult(resource->GetSharedHandle(&q.handles[i]));
        }
    }
    void send(Queue& q, ID3D11Texture2D* texture, UINT slice) {
        int slot = 0;
        while (slot < Queue::count && !q.available[slot].exchange(false))
            ++slot;
        if (slot == Queue::count)
            return;
        {
            profile::Scope span{"GPU video processing"};
            D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC view{};
            view.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
            view.Texture2D.ArraySlice = slice;
            ComPtr<ID3D11VideoProcessorInputView> input;
            check_hresult(video->CreateVideoProcessorInputView(texture, formats.Get(), &view, &input));
            D3D11_VIDEO_PROCESSOR_STREAM stream{};
            stream.Enable = TRUE;
            stream.pInputSurface = input.Get();
            check_hresult(commands->VideoProcessorBlt(processor.Get(), outputs[slot].Get(), index++, 1, &stream));
            context->End(complete.Get());
            context->Flush();
        }
        profile::Scope waiting{"Wait for GPU copy"};
        const auto start = GetTickCount64();
        HRESULT hr;
        BOOL done = FALSE;
        while ((hr = context->GetData(complete.Get(), &done, sizeof(done), 0)) == S_FALSE) {
            if (!q.enabled)
                return;
            if (GetTickCount64() - start > 1000)
                throw winrt::hresult_error(HRESULT_FROM_WIN32(ERROR_TIMEOUT));
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        check_hresult(hr);
        const int skipped = q.ready.exchange(slot);
        if (skipped >= 0)
            q.available[skipped] = true;
    }
};

// All D3D9 objects stay on the render thread, including at ResetEx.
class Reader {
    ComPtr<IDirect3DTexture9> views[Queue::count];
    ComPtr<IDirect3DQuery9> consumed[Queue::count];
    ULONGLONG pending[Queue::count]{};
    int current = -1;

  public:
    HRESULT advance(IDirect3DDevice9* device, Queue& q) {
        for (int i = 0; i < Queue::count; ++i) {
            if (!pending[i])
                continue;
            // Present submits the query. Do not flush or spin on this thread.
            const auto hr = consumed[i]->GetData(nullptr, 0, 0);
            if (FAILED(hr))
                return hr;
            if (hr == S_OK) {
                pending[i] = 0;
                q.available[i] = true;
            } else if (GetTickCount64() - pending[i] > 1000)
                return D3DERR_DEVICELOST;
        }
        const int next = q.ready.exchange(-1);
        if (next < 0)
            return S_FALSE;
        if (!views[next]) {
            HANDLE handle = q.handles[next];
            auto hr = device->CreateTexture(q.width, q.height, 1, D3DUSAGE_RENDERTARGET, D3DFMT_X8R8G8B8,
                                            D3DPOOL_DEFAULT, &views[next], &handle);
            if (FAILED(hr))
                return hr;
            hr = device->CreateQuery(D3DQUERYTYPE_EVENT, &consumed[next]);
            if (FAILED(hr))
                return hr;
        }
        if (current >= 0) {
            const auto hr = consumed[current]->Issue(D3DISSUE_END);
            if (FAILED(hr))
                return hr;
            pending[current] = GetTickCount64();
        }
        current = next;
        return S_OK;
    }
    IDirect3DTexture9* get() const {
        return current < 0 ? nullptr : views[current].Get();
    }
};
} // namespace gd::backgrounds::transfer
