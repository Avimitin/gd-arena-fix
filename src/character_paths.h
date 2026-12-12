#pragma once
#include <array>
#include <filesystem>
#include <string>
#include <string_view>

namespace gd::characters {
inline constexpr const wchar_t* names[]{L"Rio", L"Kyoka", L"Gen"};
using Paths = std::array<std::wstring, std::size(names)>;
enum class Kind { Original, Live2D, Pmx, Invalid };
inline Kind kind(std::wstring_view path) {
    if (path.empty())
        return Kind::Original;
    if (path.size() >= 32767 || path.find_first_of(L"\r\n\"") != path.npos ||
        !std::filesystem::path(path).is_absolute())
        return Kind::Invalid;
    auto ends = [&](std::wstring_view suffix) {
        return path.size() >= suffix.size() &&
               !_wcsnicmp(path.data() + path.size() - suffix.size(), suffix.data(), suffix.size());
    };
    return ends(L".model3.json") ? Kind::Live2D : ends(L".pmx") ? Kind::Pmx : Kind::Invalid;
}
} // namespace gd::characters
