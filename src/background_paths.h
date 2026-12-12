#pragma once
#include <filesystem>
#include <string>
#include <string_view>

namespace gd::backgrounds {
struct Paths {
    std::wstring songs, gameplay, result;
    bool enabled() const {
        return !songs.empty() || !gameplay.empty() || !result.empty();
    }
};
enum class Kind { Invalid, Image, Video };
inline Kind kind(const std::wstring& path) {
    if (path.empty() || path.size() >= 32767 || path.find_first_of(L"\r\n\"") != path.npos ||
        !std::filesystem::path(path).is_absolute())
        return Kind::Invalid;
    const auto ext = std::filesystem::path(path).extension().wstring();
    for (auto image : {L".jpg", L".jpeg", L".png", L".bmp", L".gif", L".tif", L".tiff", L".webp"})
        if (!_wcsicmp(ext.c_str(), image))
            return Kind::Image;
    for (auto video : {L".mp4", L".m4v", L".mov", L".wmv", L".avi", L".mkv", L".webm"})
        if (!_wcsicmp(ext.c_str(), video))
            return Kind::Video;
    return Kind::Invalid;
}
} // namespace gd::backgrounds
