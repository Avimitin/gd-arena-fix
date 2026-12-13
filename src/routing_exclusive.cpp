#include "routing_exclusive.h"
#include <cstdio>
#include <cstring>

namespace gd::routing::detail {
namespace {
bool failed(HRESULT hr, const char* operation, std::string& error) {
    if (SUCCEEDED(hr))
        return false;
    char text[256];
    sprintf_s(text, "exclusive %s failed: %08lx", operation, hr);
    error = text;
    return true;
}
HRESULT finish(IDirect3DQuery9* query, bool& pending) {
    if (!pending)
        return S_OK;
    const ULONGLONG deadline = GetTickCount64() + 50;
    HRESULT hr;
    while ((hr = query->GetData(nullptr, 0, D3DGETDATA_FLUSH)) == S_FALSE) {
        if (GetTickCount64() >= deadline)
            return E_PENDING; // retain the pending fence; never overwrite an in-flight texture
        Sleep(1);
    }
    if (hr == S_OK)
        pending = false;
    return hr;
}
} // namespace

bool ExclusiveOutput::create(IDirect3DDevice9Ex* source, HWND window, HWND focus, const MonitorInfo& monitor,
                             unsigned width, unsigned height, unsigned refresh, bool cadence, std::string& error,
                             bool allow_sharing) {
    window_ = window;
    width_ = width;
    height_ = height;
    Ptr<IDirect3D9> base;
    Ptr<IDirect3D9Ex> factory;
    if (failed(source->GetDirect3D(&base), "source factory", error) ||
        failed(base.As(&factory), "native D3D9Ex factory", error))
        return false;
    UINT adapter = UINT_MAX;
    for (UINT index = 0; index < factory->GetAdapterCount(); ++index) {
        MONITORINFOEXW info{};
        info.cbSize = sizeof(info);
        if (GetMonitorInfoW(factory->GetAdapterMonitor(index), &info) &&
            !_wcsicmp(info.szDevice, monitor.device.c_str())) {
            adapter = index;
            break;
        }
    }
    if (adapter == UINT_MAX) {
        error = "exclusive monitor has no native D3D9 adapter";
        return false;
    }
    D3DDISPLAYMODEEX desktop{sizeof(desktop)};
    if (failed(factory->GetAdapterDisplayModeEx(adapter, &desktop, nullptr), "desktop mode", error))
        return false;
    const unsigned hz = refresh ? refresh : desktop.RefreshRate;
    D3DDISPLAYMODEFILTER filter{sizeof(filter), D3DFMT_X8R8G8B8, D3DSCANLINEORDERING_PROGRESSIVE};
    D3DDISPLAYMODEEX mode{sizeof(mode)};
    bool found = false;
    for (UINT index = 0; index < factory->GetAdapterModeCountEx(adapter, &filter); ++index) {
        mode.Size = sizeof(mode);
        if (SUCCEEDED(factory->EnumAdapterModesEx(adapter, &filter, index, &mode)) && mode.Width == width &&
            mode.Height == height && mode.RefreshRate == hz) {
            found = true;
            break;
        }
    }
    if (!found) {
        error = "exclusive monitor does not support " + std::to_string(width) + "x" + std::to_string(height) + " @ " +
                std::to_string(hz) + " Hz progressive";
        return false;
    }
    D3DPRESENT_PARAMETERS pp{};
    pp.BackBufferWidth = width;
    pp.BackBufferHeight = height;
    pp.BackBufferFormat = mode.Format;
    pp.BackBufferCount = 1;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.hDeviceWindow = window;
    pp.Windowed = FALSE;
    pp.FullScreen_RefreshRateInHz = mode.RefreshRate;
    pp.PresentationInterval = cadence ? D3DPRESENT_INTERVAL_ONE : D3DPRESENT_INTERVAL_IMMEDIATE;
    // Use the original native factory method, even when its shared vtable was
    // hooked by graphics.cpp. A 3840x2160 destination must not become the game's
    // main device or be forced back to windowed by that hook.
    using Create = HRESULT(STDMETHODCALLTYPE*)(IDirect3D9Ex*, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS*,
                                               D3DDISPLAYMODEEX*, IDirect3DDevice9Ex**);
    auto create_device = reinterpret_cast<Create>(gd::original_method(factory.Get(), 20));
    const DWORD flags = D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_MULTITHREADED | D3DCREATE_FPU_PRESERVE;
    if (failed(create_device(factory.Get(), adapter, D3DDEVTYPE_HAL, focus, flags, &pp, &mode, device_.GetAddressOf()),
               "device creation", error) ||
        failed(device_->GetSwapChain(0, &chain_), "implicit swapchain", error))
        return false;
    D3DPRESENT_PARAMETERS actual{};
    if (failed(chain_->GetPresentParameters(&actual), "presentation verification", error))
        return false;
    if (actual.Windowed || actual.hDeviceWindow != window || actual.BackBufferWidth != width ||
        actual.BackBufferHeight != height || actual.FullScreen_RefreshRateInHz != mode.RefreshRate) {
        error = "exclusive device did not retain the requested fullscreen mode";
        return false;
    }
    HANDLE handle = nullptr;
    HRESULT hr = allow_sharing ? source->CreateTexture(width, height, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8,
                                                       D3DPOOL_DEFAULT, &producer_texture_, &handle)
                               : D3DERR_NOTAVAILABLE;
    if (SUCCEEDED(hr) && handle) {
        hr = device_->CreateTexture(width, height, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT,
                                    &consumer_texture_, &handle);
        shared_ = SUCCEEDED(hr);
    }
    if (!shared_) {
        // Different GPUs cannot generally open the same allocation. A CPU
        // transfer preserves arbitrary monitor selection, at a measurable cost.
        producer_texture_.Reset();
        consumer_texture_.Reset();
        if (failed(source->CreateTexture(width, height, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT,
                                         &producer_texture_, nullptr),
                   "producer texture", error) ||
            failed(device_->CreateTexture(width, height, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT,
                                          &consumer_texture_, nullptr),
                   "consumer texture", error) ||
            failed(source->CreateOffscreenPlainSurface(width, height, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &readback_,
                                                       nullptr),
                   "CPU readback", error) ||
            failed(device_->CreateOffscreenPlainSurface(width, height, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &upload_,
                                                        nullptr),
                   "CPU upload", error))
            return false;
    }
    if (failed(producer_texture_->GetSurfaceLevel(0, &producer_), "producer surface", error) ||
        failed(consumer_texture_->GetSurfaceLevel(0, &consumer_), "consumer surface", error) ||
        failed(source->CreateQuery(D3DQUERYTYPE_EVENT, &produced_), "producer fence", error) ||
        failed(device_->CreateQuery(D3DQUERYTYPE_EVENT, &consumed_), "consumer fence", error))
        return false;
    device_->SetMaximumFrameLatency(1);
    log("Exclusive output: %ls adapter=%u %ux%u @ %u Hz Windowed=0 transfer=%s", monitor.device.c_str(), adapter, width,
        height, hz, shared_ ? "shared GPU texture" : "CPU readback/upload (slower)");
    return true;
}

HRESULT ExclusiveOutput::observe(HRESULT result) {
    if (result == S_PRESENT_MODE_CHANGED || result == D3DERR_DEVICENOTRESET || result == D3DERR_DEVICELOST ||
        result == D3DERR_DEVICEHUNG || result == D3DERR_DEVICEREMOVED)
        rebuild_ = true;
    return result;
}
HRESULT ExclusiveOutput::copy(IDirect3DDevice9Ex* source_device, IDirect3DSurface9* source, const RECT& content) {
    if (broken_)
        return D3DERR_DEVICELOST;
    HRESULT hr = observe(device_->CheckDeviceState(window_));
    if (hr != S_OK)
        return hr;
    // Complete both devices' previous use before reusing the shared allocation.
    hr = observe(finish(consumed_.Get(), consumer_pending_));
    if (hr != S_OK)
        return hr;
    hr = observe(finish(produced_.Get(), producer_pending_));
    if (hr != S_OK)
        return hr;
    hr = source_device->ColorFill(producer_.Get(), nullptr, D3DCOLOR_XRGB(0, 0, 0));
    if (SUCCEEDED(hr))
        hr = source_device->StretchRect(source, nullptr, producer_.Get(), &content, D3DTEXF_LINEAR);
    if (FAILED(hr))
        return observe(hr);
    hr = produced_->Issue(D3DISSUE_END);
    if (FAILED(hr)) {
        broken_ = rebuild_ = true;
        return hr;
    }
    producer_pending_ = true;
    hr = observe(finish(produced_.Get(), producer_pending_));
    if (hr != S_OK)
        return hr;
    if (!shared_) {
        hr = source_device->GetRenderTargetData(producer_.Get(), readback_.Get());
        if (FAILED(hr))
            return observe(hr);
        D3DLOCKED_RECT input{}, output{};
        hr = readback_->LockRect(&input, nullptr, D3DLOCK_READONLY);
        if (FAILED(hr))
            return hr;
        hr = upload_->LockRect(&output, nullptr, 0);
        if (SUCCEEDED(hr)) {
            for (unsigned row = 0; row < height_; ++row)
                memcpy(static_cast<char*>(output.pBits) + size_t(row) * output.Pitch,
                       static_cast<const char*>(input.pBits) + size_t(row) * input.Pitch, size_t(width_) * 4);
            hr = upload_->UnlockRect();
        }
        const HRESULT unlocked = readback_->UnlockRect();
        if (FAILED(hr) || FAILED(unlocked))
            return FAILED(hr) ? hr : unlocked;
        hr = device_->UpdateSurface(upload_.Get(), nullptr, consumer_.Get(), nullptr);
        if (FAILED(hr))
            return observe(hr);
    }
    Ptr<IDirect3DSurface9> target;
    hr = chain_->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &target);
    if (SUCCEEDED(hr))
        hr = device_->StretchRect(consumer_.Get(), nullptr, target.Get(), nullptr, D3DTEXF_NONE);
    // Fence even a failed destination copy: a queued read must complete before
    // the producer is allowed to write this allocation again.
    const HRESULT fence = consumed_->Issue(D3DISSUE_END);
    if (FAILED(fence)) {
        broken_ = rebuild_ = true;
        return fence;
    }
    consumer_pending_ = true;
    // Submit the read now, including when Present is skipped after a failure.
    consumed_->GetData(nullptr, 0, D3DGETDATA_FLUSH);
    return observe(hr);
}
HRESULT ExclusiveOutput::present() {
    return observe(device_->PresentEx(nullptr, nullptr, nullptr, nullptr, 0));
}
} // namespace gd::routing::detail
