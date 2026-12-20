#pragma once
#include "mod.h"
#include <cwchar>
#include <cstdlib>

namespace gd {
inline bool supported_resolution(unsigned w, unsigned h) {
    return (w == 1280 && h == 720) || (w == 1920 && h == 1080) || (w == 2560 && h == 1440) || (w == 3840 && h == 2160);
}
inline bool valid_config(const Config& v) {
    return supported_resolution(v.width, v.height) && v.refresh >= 60;
}
inline unsigned read_setting(const wchar_t* key, unsigned fb, const wchar_t* path) {
    unsigned r = GetPrivateProfileIntW(L"display", key, fb, path);
    wchar_t env[80], val[80];
    return swprintf_s(env, L"GDMOD_%s", key), GetEnvironmentVariableW(env, val, 80) ? wcstoul(val, nullptr, 10) : r;
}
inline bool read_guitar_two_player(const wchar_t* path) {
    return read_setting(L"ExperimentalGuitar2P", 0, path) == 1 && read_setting(L"KeyboardNavigation", 0, path) == 1;
}
inline Config read_config(const wchar_t* path) {
    Config r;
    if (read_setting(L"HandSync", 0, path) == 1) {
        const auto ms = read_setting(L"HandSyncMs", 100, path);
        r.hand_sync_ms = ms <= 100 ? ms : 0;
        r.hand_sync_judge_at_pick = read_setting(L"HandSyncJudgeAtPick", 0, path) == 1;
        r.hand_sync_replacement_miss = read_setting(L"HandSyncReplacedPickCountsAsMiss", 1, path) != 0;
    }
    r.width = read_setting(L"Width", 1920, path), r.height = read_setting(L"Height", 1080, path),
    r.refresh = read_setting(L"Refresh", 60, path), r.diagnostics = read_setting(L"Diagnostics", 0, path) != 0,
    r.disable_live2d = read_setting(L"DisableLive2D", 1, path) != 0,
    r.disable_side_compositing = read_setting(L"DisableSideCompositing", 1, path) != 0,
    r.animation_timing = read_setting(L"AnimationTiming", 0, path),
    r.note_smoothing = read_setting(L"NoteSmoothing", 1, path) != 0,
    r.autoplay = read_setting(L"AutoPlay", 0, path) == 1, r.guitar_two_player = read_guitar_two_player(path),
    r.keyboard_navigation = read_setting(L"KeyboardNavigation", 0, path) == 1,
    r.fast_login = read_setting(L"FastLogin", 0, path) == 1,
    r.fast_startup = read_setting(L"FastStartup", 0, path) == 1,
    r.live2d_auto_fit = GetPrivateProfileIntW(L"characters", L"AutoFit", 1, path) == 1;
    std::wstring file(32768, 0);
    auto str = [&](const wchar_t* sec, const wchar_t* key, std::wstring& v) {
        const auto n = GetPrivateProfileStringW(sec, key, L"", file.data(), DWORD(file.size()), path);
        (void)(n && n < file.size() - 1 && (v.assign(file.data(), n), 1));
    };
    str(L"backgrounds", L"SongSelect", r.backgrounds.songs), str(L"backgrounds", L"Gameplay", r.backgrounds.gameplay),
        str(L"backgrounds", L"ScoreResult", r.backgrounds.result);
    for (size_t i = 0; i < backgrounds::difficulty_keys.size(); ++i)
        str(L"backgrounds", backgrounds::difficulty_keys[i], r.backgrounds.overrides[i]);
    for (size_t i = 0; i < notes::guitar_keys.size(); ++i)
        str(L"notes", notes::guitar_keys[i], r.notes.guitar[i]);
    for (size_t i = 0; i < notes::drum_keys.size(); ++i)
        str(L"notes", notes::drum_keys[i], r.notes.drum[i]);
    str(L"notes", notes::hit_effect_keys[0], r.guitar_hit_effect);
    str(L"notes", notes::hit_effect_keys[1], r.drum_hit_effect);
    for (size_t i = 0; i < shutters::keys.size(); ++i)
        str(L"shutters", shutters::keys[i], r.shutters.values[i]);
    for (size_t i = 0; i < r.characters.size(); ++i) {
        str(L"characters", characters::names[i], r.characters[i]);
        auto s = [&](const wchar_t* sfx, int fb, int lo, int hi) {
            const int v =
                int(GetPrivateProfileIntW(L"characters", (std::wstring(characters::names[i]) + sfx).c_str(), fb, path));
            return v >= lo && v <= hi ? v : fb;
        };
        r.placement[i] = {s(L"Scale", 100, 25, 300), s(L"X", 0, -100, 100), s(L"Y", 0, -100, 100)};
    }
    for (size_t i = 0; i < std::size(navigation::bindings); ++i) {
        wchar_t val[64]{};
        GetPrivateProfileStringW(L"display", navigation::bindings[i].name, navigation::bindings[i].fallback, val, 64,
                                 path);
        auto b = navigation::parse_binding(val);
        for (size_t j = 0; j < i; ++j)
            (void)(b.conflicts(r.keys.values[j]) && (b = {}, 1));
        r.keys.values[i] = b;
    }
    return r;
}
} // namespace gd
