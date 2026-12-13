#pragma once
#include "mod.h"
#include <array>
#include <memory>
#include <wrl/client.h>

namespace gd::backgrounds {
enum class Scene { None, Songs, Gameplay, Result };
struct Detector {
    unsigned frame = 0;
    bool initialized = false;
    Scene active = Scene::None;
    double until = 0;
    Scene sample(bool attract, bool selection, int stage, int play, unsigned play_frame, unsigned result_state,
                 bool panel, double now) {
        const bool playing = initialized && play_frame != frame && play_frame > 0;
        initialized = true;
        frame = play_frame;
        if (attract || selection || play != 5) {
            active = Scene::None;
            return !attract && selection && stage == 7 ? Scene::Songs : Scene::None;
        }
        // Native counters can remain set after a level and hold for several presents at high refresh.
        if (playing) {
            // Result state 1 runs throughout the song. Only the transition
            // to state 2 starts the score sequence.
            active = result_state >= 2 ? Scene::Result : panel ? Scene::Gameplay : Scene::None;
            until = now + .1;
        }
        return now < until ? active : Scene::None;
    }
};
struct Frame {
    unsigned width = 0, height = 0;
    std::vector<uint8_t> pixels;
};
// Only the render thread owns these resources. Only still images use a CPU upload.
class FrameUpload {
    using Texture = Microsoft::WRL::ComPtr<IDirect3DTexture9>;
    Texture display;
    std::array<Texture, 3> staging;
    size_t next = 0;
    unsigned width = 0, height = 0;

  public:
    HRESULT upload(IDirect3DDevice9* device, const Frame& frame);
    IDirect3DTexture9* get() const {
        return display.Get();
    }
};
namespace transfer {
class Reader;
}
// A one-frame mailbox. The decoder never touches the game device.
class Stream {
    struct State;
    std::shared_ptr<State> state;
    FrameUpload texture;
    Frame still;
    std::unique_ptr<transfer::Reader> reader;

  public:
    explicit Stream(const std::wstring& path);
    ~Stream();
    Stream(const Stream&) = delete;
    Stream& operator=(const Stream&) = delete;
    // Only still images are delivered as CPU pixels.
    bool take(Frame& frame);
    HRESULT advance(IDirect3DDevice9* device);
    IDirect3DTexture9* get() const;
    bool shared() const;
    bool failed() const;
};
void update();
void record_gap(double seconds);
void report_uploads();
inline bool main_region(const RECT* rect) {
    return rect && rect->left == 691 && rect->top == 0 && rect->right == 2611 && rect->bottom == 1080;
}
IDirect3DTexture9* replacement(IDirect3DDevice9* device);
IDirect3DBaseTexture9* substitute(IDirect3DBaseTexture9* original);
void reset();
} // namespace gd::backgrounds
