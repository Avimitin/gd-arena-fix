#pragma once
#include <d3d9.h>
#include <string>
#include <vector>

namespace gd::display {
// Both Studio and the fullscreen presenter must use the same adapter,
// pixel format, scan order and integer refresh values.
struct Modes {
    UINT adapter = UINT_MAX;
    D3DDISPLAYMODEEX desktop{sizeof(D3DDISPLAYMODEEX)};
    std::vector<D3DDISPLAYMODEEX> progressive;
    bool complete = false;

    const D3DDISPLAYMODEEX* find(unsigned width, unsigned height, unsigned refresh) const {
        const unsigned hz = refresh ? refresh : desktop.RefreshRate;
        for (const auto& mode : progressive)
            if (mode.Width == width && mode.Height == height && mode.RefreshRate == hz)
                return &mode;
        return nullptr;
    }
};

inline Modes enumerate(IDirect3D9Ex* factory, const std::wstring& device) {
    Modes result;
    if (!factory)
        return result;
    for (UINT index = 0; index < factory->GetAdapterCount(); ++index) {
        MONITORINFOEXW info{};
        info.cbSize = sizeof(info);
        if (GetMonitorInfoW(factory->GetAdapterMonitor(index), &info) && !_wcsicmp(info.szDevice, device.c_str())) {
            result.adapter = index;
            break;
        }
    }
    if (result.adapter == UINT_MAX ||
        FAILED(factory->GetAdapterDisplayModeEx(result.adapter, &result.desktop, nullptr)))
        return result;
    D3DDISPLAYMODEFILTER filter{sizeof(filter), D3DFMT_X8R8G8B8, D3DSCANLINEORDERING_PROGRESSIVE};
    const UINT count = factory->GetAdapterModeCountEx(result.adapter, &filter);
    result.complete = count > 0 && result.desktop.RefreshRate > 0;
    for (UINT index = 0; index < count; ++index) {
        D3DDISPLAYMODEEX mode{sizeof(mode)};
        if (SUCCEEDED(factory->EnumAdapterModesEx(result.adapter, &filter, index, &mode)) && mode.RefreshRate)
            result.progressive.push_back(mode);
        else
            result.complete = false;
    }
    return result;
}
} // namespace gd::display
