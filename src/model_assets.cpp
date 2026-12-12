#include "model_assets.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <fstream>

namespace gd::characters {
namespace fs = std::filesystem;
// Count decoded texels, since a small compressed file can still allocate
// hundreds of MiB in the game. Bound decoder input separately.
void TextureBudget::fit(unsigned& width, unsigned& height) {
    if (!width || !height || width > 8192 || height > 8192)
        throw std::runtime_error("unsupported texture dimensions");
    if (width > 4096 || height > 4096) {
        width = (width + 1) / 2;
        height = (height + 1) / 2;
    }
    if (width * height > remaining)
        throw std::runtime_error("texture budget exceeded");
    remaining -= width * height;
}
Bytes read_file(const fs::path& path, size_t limit) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    auto n = std::streamoff(f.tellg());
    if (n <= 0 || uint64_t(n) > limit)
        throw std::runtime_error("missing or oversized asset");
    Bytes bytes(static_cast<size_t>(n));
    f.seekg(0);
    if (!f.read(reinterpret_cast<char*>(bytes.data()), n))
        throw std::runtime_error("incomplete asset");
    return bytes;
}
fs::path asset(const fs::path& root, const fs::path& ref) {
    if (ref.empty() || ref.has_root_path() || ref.native().find_first_of(L":\0", 0, 2) != std::wstring::npos)
        throw std::runtime_error("invalid asset path");
    auto file = fs::canonical(root / ref);
    auto relative = file.lexically_relative(fs::canonical(root));
    if (relative.empty() || *relative.begin() == L".." || !fs::is_regular_file(file))
        throw std::runtime_error("asset outside model directory");
    return file;
}

namespace {
void require(bool ok) {
    if (!ok)
        throw std::runtime_error("invalid or unsupported PMX resource");
}
struct Reader {
    std::span<const uint8_t> data;
    bool utf8 = false;
    auto take(size_t bytes) {
        require(bytes <= data.size());
        auto view = data.first(bytes);
        data = data.subspan(bytes);
        return view;
    }
    template <class T> T get() {
        T value;
        memcpy(&value, take(sizeof(T)).data(), sizeof(T));
        return value;
    }
    unsigned count(unsigned max) {
        unsigned n = get<unsigned>();
        require(n <= max);
        return n;
    }
    void skip_string() {
        take(count(1 << 24));
    }
    std::wstring path() {
        auto text = take(count(32766));
        require(!text.empty());
        std::wstring out;
        if (utf8) {
            auto src = reinterpret_cast<const char*>(text.data());
            out.resize(text.size());
            int n =
                MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, src, int(text.size()), out.data(), int(out.size()));
            require(n > 0);
            out.resize(n);
        } else {
            require(text.size() % 2 == 0);
            out.resize(text.size() / 2);
            memcpy(out.data(), text.data(), text.size());
        }
        require(out.find(L'\0') == out.npos);
        return out;
    }
    unsigned index(unsigned width) {
        if (width == 1)
            return get<uint8_t>();
        if (width == 2)
            return get<uint16_t>();
        return get<unsigned>();
    }
    int signed_index(unsigned width) {
        if (width == 1)
            return get<int8_t>();
        if (width == 2)
            return get<int16_t>();
        return get<int>();
    }
};
} // namespace

// Read only the geometry, UVs and material tables. A PMX model can be
// displayed in its rest pose without evaluating bones, morphs or physics.
Mesh parse_pmx(std::span<const uint8_t> bytes, const fs::path& root) {
    Reader r{bytes};
    require(!memcmp(r.take(4).data(), "PMX ", 4));
    const float version = r.get<float>();
    require((version == 2.f || version == 2.1f) && r.get<uint8_t>() == 8);
    auto header = r.take(8);
    require(header[0] <= 1 && header[1] <= 4);
    r.utf8 = header[0] != 0;
    for (auto width : header.subspan(2))
        require(width == 1 || width == 2 || width == 4);
    for (int i = 0; i < 4; ++i)
        r.skip_string();
    Mesh mesh;
    auto& vertices = mesh.vertices;
    const unsigned n = r.count(1000000);
    require(n && n <= r.data.size() / sizeof(Vertex));
    vertices.reserve(n);
    float lo[3]{1e9f, 1e9f, 1e9f}, hi[3]{-1e9f, -1e9f, -1e9f};
    for (unsigned i = 0; i < n; ++i) {
        const auto v = r.get<Vertex>();
        const float coords[]{v.x, v.y, v.z, v.nx, v.ny, v.nz, v.u, v.v};
        for (float f : coords)
            require(std::isfinite(f) && std::abs(f) < 1e8f);
        for (int k = 0; k < 3; k++) {
            lo[k] = std::min(lo[k], coords[k]);
            hi[k] = std::max(hi[k], coords[k]);
        }
        vertices.push_back(v);
        r.take(16 * header[1]);
        const int bone = header[5];
        const int weights[]{bone, 2 * bone + 4, 4 * bone + 16, 2 * bone + 40, 4 * bone + 16};
        const auto mode = r.get<uint8_t>();
        require(mode < std::size(weights));
        r.take(weights[mode] + 4);
    }
    const float diameter = std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]});
    require(diameter > 1e-6f);
    mesh.half_width = (hi[0] - lo[0]) / diameter;
    mesh.half_height = (hi[1] - lo[1]) / diameter;
    for (auto& v : vertices) {
        v.x = (2 * v.x - lo[0] - hi[0]) / diameter;
        v.y = (2 * v.y - lo[1] - hi[1]) / diameter;
        v.z = (2 * v.z - lo[2] - hi[2]) / diameter;
    }
    const unsigned count = r.count(6000000);
    require(count && count % 3 == 0 && count <= r.data.size() / header[2]);
    mesh.indices.reserve(count);
    for (unsigned i = 0; i < count; ++i) {
        unsigned index = r.index(header[2]);
        require(index < n);
        mesh.indices.push_back(index);
    }
    auto textures = r.count(1024);
    for (unsigned i = 0; i < textures; ++i)
        mesh.textures.emplace_back(r.path());
    const unsigned parts = r.count(4096);
    unsigned remaining = count;
    for (unsigned i = 0; i < parts; ++i) {
        r.skip_string();
        r.skip_string();
        Material m{};
        for (auto& c : m.color) {
            c = r.get<float>();
            require(std::isfinite(c));
            c = std::clamp(c, 0.f, 1.f);
        }
        r.take(28);
        m.double_sided = (r.get<uint8_t>() & 1) != 0;
        r.take(20);
        m.texture = r.signed_index(header[3]);
        require(m.texture >= -1 && m.texture < int(textures));
        r.take(header[3] + 1);
        auto shared = r.get<uint8_t>();
        require(shared <= 1);
        r.take(shared ? 1 : header[3]);
        r.skip_string();
        m.count = r.count(remaining);
        require(m.count % 3 == 0);
        remaining -= m.count;
        mesh.materials.push_back(m);
    }
    require(!remaining);
    // Resolve only referenced diffuse maps. Packs can also list optional
    // sphere/toon textures or hidden materials with missing files.
    std::vector<bool> used(textures);
    for (const auto& m : mesh.materials) {
        if (m.count && m.color[3] > 0 && m.texture >= 0 && !used[m.texture]) {
            auto& file = mesh.textures[m.texture];
            file = asset(root, file);
            used[m.texture] = true;
        }
    }
    return mesh;
}
} // namespace gd::characters
