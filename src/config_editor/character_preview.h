#pragma once
#include <filesystem>
#include <string>
namespace editor {
struct Portrait {
    std::wstring png;
    float nativeScale = 1, nativeX = 0, nativeY = 0;
};
Portrait character_preview(const std::filesystem::path& path, unsigned slot);
} // namespace editor
