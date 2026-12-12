#pragma once
#include <array>
#include <filesystem>
#include <string>
#include <string_view>

namespace gd::characters {
inline constexpr const wchar_t* names[]{L"Rio", L"Kyoka", L"Gen"};
using Paths = std::array<std::wstring, std::size(names)>;
// Percentages of the original character viewport, applied after automatic framing.
struct Placement {
    int scale = 100, x = 0, y = 0;
    bool changed() const {
        return scale != 100 || x || y;
    }
    void apply(float* matrix) const {
        for (int i = 0; i < 16; i += 4) {
            matrix[i] = matrix[i] * (scale * .01f) + matrix[i + 3] * (x * .02f);
            matrix[i + 1] = matrix[i + 1] * (scale * .01f) - matrix[i + 3] * (y * .02f);
        }
    }
};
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
