#pragma once
#include "routing.h"
#include <wrl/client.h>

namespace gd::routing::detail {
// One independent fullscreen device per selected display. The game's rendering
// device retains its four logical sources; it never owns a fullscreen group.
class ExclusiveOutput {
  public:
    bool create(IDirect3DDevice9Ex* source, HWND window, HWND focus, const MonitorInfo& monitor, unsigned width,
                unsigned height, unsigned refresh, bool cadence, std::string& error, bool allow_sharing = true);
    HRESULT copy(IDirect3DDevice9Ex* source_device, IDirect3DSurface9* source, const RECT& content);
    HRESULT present();
    IDirect3DSwapChain9* chain() const {
        return chain_.Get();
    }
    bool needs_rebuild() const {
        return rebuild_;
    }
    bool shared() const {
        return shared_;
    }

  private:
    template <class T> using Ptr = Microsoft::WRL::ComPtr<T>;
    Ptr<IDirect3DDevice9Ex> device_;
    Ptr<IDirect3DSwapChain9> chain_;
    Ptr<IDirect3DTexture9> producer_texture_, consumer_texture_;
    Ptr<IDirect3DSurface9> producer_, consumer_, readback_, upload_;
    Ptr<IDirect3DQuery9> produced_, consumed_;
    bool producer_pending_ = false, consumer_pending_ = false;
    bool shared_ = false, rebuild_ = false, broken_ = false;
    HWND window_ = nullptr;
    unsigned width_ = 0, height_ = 0;
    HRESULT observe(HRESULT result);
};
} // namespace gd::routing::detail
