#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d9.h>
#include <bit>
#include <type_traits>
#include <utility>
#include "game_profile.h"
#include "model_assets.h"

namespace gd {
template <class K> inline size_t flat_hash(const K& key) noexcept {
    uint64_t h = 0;
    if constexpr (std::is_pointer_v<K>)
        h = reinterpret_cast<uintptr_t>(key);
    else if constexpr (std::is_integral_v<K>)
        h = uint64_t(key);
    else {
        h = 14695981039346656037ULL;
        for (size_t i = 0; i < sizeof(K); ++i)
            h = (h ^ reinterpret_cast<const uint8_t*>(&key)[i]) * 1099511628211ULL;
        return size_t(h);
    }
    return h ^= h >> 33, h *= 0xff51afd7ed558ccdULL, size_t(h ^ (h >> 33));
}
template <class K> struct DefaultFlatHash {
    size_t operator()(const K& k) const noexcept {
        return flat_hash(k);
    }
};
template <class K, class V, class H = DefaultFlatHash<K>> class FlatMap {
    struct Slot {
        K first{};
        V second{};
    };
    std::vector<uint8_t> ctrl_;
    std::vector<Slot> slots_;
    size_t size_ = 0, used_ = 0;
    void grow(size_t cap) {
        cap = std::max<size_t>(16, std::bit_ceil(cap));
        auto oc = std::move(ctrl_);
        auto os = std::move(slots_);
        ctrl_.assign(cap, 0), slots_.resize(cap), size_ = used_ = 0;
        for (size_t i = 0, m = cap - 1; i < oc.size(); ++i)
            if (oc[i] == 1) {
                size_t idx = H{}(os[i].first) & m;
                while (ctrl_[idx] == 1)
                    idx = (idx + 1) & m;
                ctrl_[idx] = 1, slots_[idx] = std::move(os[i]), ++size_, ++used_;
            }
    }

  public:
    size_t size() const noexcept {
        return size_;
    }
    bool empty() const noexcept {
        return !size_;
    }
    void clear() noexcept {
        std::fill(ctrl_.begin(), ctrl_.end(), uint8_t(0)), size_ = used_ = 0;
    }
    void reserve(size_t n) {
        (void)(n * 4 >= ctrl_.size() * 3 && (grow(n * 2), true));
    }
    Slot* find(const K& k) noexcept {
        if (!size_)
            return nullptr;
        for (size_t m = ctrl_.size() - 1, i = H{}(k)&m;; i = (i + 1) & m)
            if (!ctrl_[i] || (ctrl_[i] == 1 && slots_[i].first == k))
                return ctrl_[i] ? &slots_[i] : nullptr;
    }
    const Slot* find(const K& k) const noexcept {
        return const_cast<FlatMap*>(this)->find(k);
    }
    V* find_ptr(const K& k) noexcept {
        auto* s = find(k);
        return s ? &s->second : nullptr;
    }
    const V* find_ptr(const K& k) const noexcept {
        auto* s = find(k);
        return s ? &s->second : nullptr;
    }
    Slot* end() noexcept {
        return nullptr;
    }
    const Slot* end() const noexcept {
        return nullptr;
    }
    bool contains(const K& k) const noexcept {
        return find(k) != nullptr;
    }
    std::pair<Slot*, bool> try_emplace(const K& k, V&& val = V{}) {
        (void)((used_ + 1) * 4 >= ctrl_.size() * 3 &&
               (grow(ctrl_.empty() ? 16 : (size_ * 2 >= ctrl_.size() ? ctrl_.size() * 2 : ctrl_.size())), true));
        size_t m = ctrl_.size() - 1, tomb = SIZE_MAX;
        for (size_t i = H{}(k)&m;; i = (i + 1) & m) {
            if (!ctrl_[i]) {
                const size_t dst = tomb != SIZE_MAX ? tomb : i;
                return used_ += (tomb == SIZE_MAX), ++size_, ctrl_[dst] = 1, slots_[dst] = {k, std::move(val)},
                                                             std::pair{&slots_[dst], true};
            }
            if (ctrl_[i] == 1 && slots_[i].first == k)
                return {&slots_[i], false};
            tomb = (ctrl_[i] == 2 && tomb == SIZE_MAX) ? i : tomb;
        }
    }
    std::pair<Slot*, bool> emplace(const K& k, V val) {
        return try_emplace(k, std::move(val));
    }
    V& operator[](const K& k) {
        return try_emplace(k).first->second;
    }
    void erase(const K& k) noexcept {
        if (auto* s = find(k))
            ctrl_[size_t(s - slots_.data())] = 2, s->second = V{}, --size_;
    }
    template <class Pred> void erase_if(Pred pred) {
        for (size_t i = 0; i < ctrl_.size(); ++i)
            (void)(ctrl_[i] == 1 && pred(slots_[i]) && (ctrl_[i] = 2, slots_[i].second = V{}, --size_, true));
    }
};
template <class K, class V, class H, class Pred> void erase_if(FlatMap<K, V, H>& m, Pred p) {
    m.erase_if(p);
}

namespace display {
struct Modes {
    UINT adapter = UINT_MAX;
    D3DDISPLAYMODEEX desktop{sizeof(D3DDISPLAYMODEEX)};
    std::vector<D3DDISPLAYMODEEX> progressive;
    bool complete = false;
    const D3DDISPLAYMODEEX* find(unsigned w, unsigned h, unsigned hz) const {
        hz = hz ? hz : desktop.RefreshRate;
        for (const auto& m : progressive)
            if (m.Width == w && m.Height == h && m.RefreshRate == hz)
                return &m;
        return nullptr;
    }
};
inline Modes enumerate(IDirect3D9Ex* fac, const std::wstring& dev) {
    Modes r;
    for (UINT i = 0; fac && i < fac->GetAdapterCount() && r.adapter == UINT_MAX; ++i) {
        MONITORINFOEXW mi{};
        mi.cbSize = sizeof(mi);
        (void)(GetMonitorInfoW(fac->GetAdapterMonitor(i), &mi) && !_wcsicmp(mi.szDevice, dev.c_str()) &&
               (r.adapter = i, true));
    }
    if (r.adapter == UINT_MAX || FAILED(fac->GetAdapterDisplayModeEx(r.adapter, &r.desktop, nullptr)))
        return r;
    D3DDISPLAYMODEFILTER flt{sizeof(flt), D3DFMT_X8R8G8B8, D3DSCANLINEORDERING_PROGRESSIVE};
    const UINT n = fac->GetAdapterModeCountEx(r.adapter, &flt);
    r.complete = n > 0 && r.desktop.RefreshRate > 0;
    for (UINT i = 0; i < n; ++i) {
        D3DDISPLAYMODEEX m{sizeof(m)};
        (SUCCEEDED(fac->EnumAdapterModesEx(r.adapter, &flt, i, &m)) && m.RefreshRate) ? r.progressive.push_back(m)
                                                                                      : (void)(r.complete = false);
    }
    return r;
}
} // namespace display

struct Config {
    unsigned width = 1920, height = 1080, refresh = 60, animation_timing = 0;
    unsigned hand_sync_ms = 0;
    bool hand_sync_judge_at_pick = false, hand_sync_replacement_miss = true;
    bool diagnostics = false, profile_notes = false, disable_live2d = true, disable_side_compositing = true,
         note_smoothing = true, autoplay = false, guitar_two_player = false, keyboard_navigation = false,
         fast_login = false, fast_startup = false, live2d_auto_fit = true;
    characters::Paths characters;
    backgrounds::Paths backgrounds;
    notes::Paths notes;
    std::wstring guitar_hit_effect, drum_hit_effect;
    shutters::Paths shutters;
    std::array<characters::Placement, std::size(characters::names)> placement{};
    navigation::KeyMap keys;
    bool guitar_hit_effect_enabled() const {
        return !guitar_hit_effect.empty();
    }
    bool drum_hit_effect_enabled() const {
        return !drum_hit_effect.empty();
    }
    bool hit_effects_enabled() const {
        return guitar_hit_effect_enabled() || drum_hit_effect_enabled();
    }
};
extern Config config;
extern HMODULE self, game;
void log(const char* format, ...);
double seconds();
bool write_memory(void* destination, const void* source, size_t size);
void** import_slot(HMODULE module, const char* name);
void** import_ordinal(HMODULE module, const char* dll, unsigned ordinal);
std::string sha256_file(const wchar_t* path);
bool validate_game(HMODULE module);
inline void* at(uintptr_t va) {
    return reinterpret_cast<uint8_t*>(game) + (va - target::get().preferred_base);
}
template <class T = uint32_t> T& memory(uintptr_t va) {
    return *static_cast<T*>(at(va));
}
struct ExtraHook {
    void *target, *replacement, **original;
};
void set_transaction_hooks(std::vector<ExtraHook> hooks);
void hook_method(void* object, size_t count, size_t index, void* replacement);
void* original_method(void* object, size_t index);
void wrap_factory(IDirect3D9Ex* factory);
bool fit_output_window(HWND window, bool windowed, HMONITOR monitor);
bool compose();
IDirect3DSurface9* present_routed_overlay(IDirect3DDevice9Ex* native, IDirect3DSurface9* main, HWND output,
                                          unsigned width, unsigned height, bool stretch);
void release_canvas();
IDirect3DSurface9* physical_backbuffer();
void install_timing_and_present();
void initialize();
void capture_diagnostic_frame();
bool save_surface_bmp(IDirect3DDevice9Ex* owner, IDirect3DSurface9* surface, const wchar_t* path);
} // namespace gd
