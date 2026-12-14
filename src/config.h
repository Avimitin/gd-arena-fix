#pragma once
#include "mod.h"
#include <cwchar>
#include <cstdlib>

namespace gd {
inline bool supported_resolution(unsigned width, unsigned height) {
    return (width == 1280 && height == 720) || (width == 1920 && height == 1080) || (width == 2560 && height == 1440) ||
           (width == 3840 && height == 2160);
}
inline bool valid_config(const Config& value) {
    return supported_resolution(value.width, value.height) && value.refresh >= 60;
}
inline unsigned read_setting(const wchar_t* key, unsigned fallback, const wchar_t* path) {
    unsigned result = GetPrivateProfileIntW(L"display", key, fallback, path);
    wchar_t environment[80], value[80];
    swprintf_s(environment, L"GDMOD_%s", key);
    if (GetEnvironmentVariableW(environment, value, 80))
        result = wcstoul(value, nullptr, 10);
    return result;
}
inline bool read_guitar_two_player(const wchar_t* path) {
    return read_setting(L"ExperimentalGuitar2P", 0, path) == 1;
}
inline Config read_config(const wchar_t* path) {
    Config result;
    result.width = read_setting(L"Width", 1920, path);
    result.height = read_setting(L"Height", 1080, path);
    result.refresh = read_setting(L"Refresh", 60, path);
    result.diagnostics = read_setting(L"Diagnostics", 0, path) != 0;
    result.disable_live2d = read_setting(L"DisableLive2D", 1, path) != 0;
    result.disable_side_compositing = read_setting(L"DisableSideCompositing", 1, path) != 0;
    result.animation_timing = read_setting(L"AnimationTiming", 0, path);
    result.note_smoothing = read_setting(L"NoteSmoothing", 1, path) != 0;
    result.autoplay = read_setting(L"AutoPlay", 0, path) == 1;
    result.guitar_two_player = read_guitar_two_player(path);
    result.keyboard_navigation = read_setting(L"KeyboardNavigation", 0, path) == 1;
    result.fast_login = read_setting(L"FastLogin", 0, path) == 1;
    result.fast_startup = read_setting(L"FastStartup", 0, path) == 1;
    result.live2d_auto_fit = GetPrivateProfileIntW(L"characters", L"AutoFit", 1, path) == 1;
    std::wstring file(32768, 0);
    auto background = [&](const wchar_t* key, std::wstring& value) {
        const auto n = GetPrivateProfileStringW(L"backgrounds", key, L"", file.data(), DWORD(file.size()), path);
        if (n && n < file.size() - 1)
            value.assign(file.data(), n);
    };
    background(L"SongSelect", result.backgrounds.songs);
    background(L"Gameplay", result.backgrounds.gameplay);
    for (size_t i = 0; i < backgrounds::difficulty_keys.size(); ++i)
        background(backgrounds::difficulty_keys[i], result.backgrounds.overrides[i]);
    background(L"ScoreResult", result.backgrounds.result);
    for (size_t i = 0; i < result.characters.size(); ++i) {
        const auto n =
            GetPrivateProfileStringW(L"characters", characters::names[i], L"", file.data(), DWORD(file.size()), path);
        if (n && n < file.size() - 1)
            result.characters[i].assign(file.data(), n);
        auto setting = [&](const wchar_t* suffix, int fallback, int lo, int hi) {
            const auto key = std::wstring(characters::names[i]) + suffix;
            const int v = static_cast<int>(GetPrivateProfileIntW(L"characters", key.c_str(), fallback, path));
            return v >= lo && v <= hi ? v : fallback;
        };
        result.placement[i] = {setting(L"Scale", 100, 25, 300), setting(L"X", 0, -100, 100),
                               setting(L"Y", 0, -100, 100)};
    }
    for (size_t i = 0; i < std::size(navigation::bindings); i++) {
        auto spec = navigation::bindings[i];
        wchar_t value[64]{};
        GetPrivateProfileStringW(L"display", spec.name, spec.fallback, value, 64, path);
        auto binding = navigation::parse_binding(value);
        for (size_t j = 0; j < i; j++)
            if (binding.conflicts(result.keys.values[j]))
                binding = {};
        result.keys.values[i] = binding;
    }
    return result;
}
} // namespace gd
