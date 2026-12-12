#pragma once
#include "character_paths.h"
#include <cstdint>
#include <span>
#include <vector>

namespace gd::characters {
using Bytes = std::vector<uint8_t>;
struct TextureBudget {
    unsigned remaining = 4096 * 4096;
    void fit(unsigned& width, unsigned& height);
    void inspect_pmx(const Bytes& data, unsigned& width, unsigned& height);
    void prepare_png(Bytes& data);
};
Bytes read_file(const std::filesystem::path& path, size_t limit);
std::filesystem::path asset(const std::filesystem::path& root, const std::filesystem::path& ref);
struct Vertex {
    float x, y, z, nx, ny, nz, u, v;
};
struct Material {
    float color[4];
    int texture;
    unsigned count;
    bool double_sided;
};
struct Mesh {
    float half_width{}, half_height{};
    std::vector<Vertex> vertices;
    std::vector<unsigned> indices;
    std::vector<std::filesystem::path> textures;
    std::vector<Material> materials;
};
Mesh parse_pmx(std::span<const uint8_t> bytes, const std::filesystem::path& root);
} // namespace gd::characters
