#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gd::characters {
inline constexpr const wchar_t* names[]{L"Rio", L"Kyoka", L"Gen"};
using Paths = std::array<std::wstring, std::size(names)>;
using Bytes = std::vector<uint8_t>;
struct Placement {
    int scale = 100, x = 0, y = 0;
    bool changed() const {
        return scale != 100 || x || y;
    }
    void apply(float* m) const {
        for (int i = 0; i < 16; i += 4)
            m[i] = m[i] * (scale * .01f) + m[i + 3] * (x * .02f),
            m[i + 1] = m[i + 1] * (scale * .01f) - m[i + 3] * (y * .02f);
    }
};
enum class Kind { Original, Live2D, Pmx, Image, Invalid };
inline constexpr const wchar_t* image_extensions[]{L".jpg", L".jpeg", L".png",  L".bmp",
                                                   L".gif", L".tif",  L".tiff", L".webp"};
inline constexpr const wchar_t* video_extensions[]{L".mp4", L".m4v", L".mov", L".wmv", L".avi", L".mkv", L".webm"};
inline bool has_extension(std::wstring_view path, std::span<const wchar_t* const> exts) {
    const auto ext = std::filesystem::path(path).extension().wstring();
    return !ext.empty() &&
           std::any_of(exts.begin(), exts.end(), [&](const wchar_t* e) { return !_wcsicmp(ext.c_str(), e); });
}
inline constexpr auto kind = [](std::wstring_view path) {
    auto ends = [&](std::wstring_view s) {
        return path.size() >= s.size() && !_wcsnicmp(path.data() + path.size() - s.size(), s.data(), s.size());
    };
    return path.empty() ? Kind::Original
           : (path.size() >= 32767 || path.find_first_of(L"\r\n\"") != path.npos ||
              !std::filesystem::path(path).is_absolute())
               ? Kind::Invalid
           : ends(L".model3.json")                 ? Kind::Live2D
           : ends(L".pmx")                         ? Kind::Pmx
           : has_extension(path, image_extensions) ? Kind::Image
                                                   : Kind::Invalid;
};
struct TextureBudget {
    unsigned remaining = 4096 * 4096;
    void fit(unsigned& w, unsigned& h) {
        (void)((!w || !h || w > 8192 || h > 8192) && (throw std::runtime_error("unsupported texture dimensions"), 0));
        (void)((w > 4096 || h > 4096) && (w = (w + 1) / 2, h = (h + 1) / 2));
        (void)(w * h > remaining && (throw std::runtime_error("texture budget exceeded"), 0));
        remaining -= w * h;
    }
    void inspect_pmx(const Bytes& data, unsigned& width, unsigned& height);
    void prepare_png(Bytes& data);
};
inline Bytes read_file(const std::filesystem::path& path, size_t limit) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    const auto n = std::streamoff(f.tellg());
    if (n <= 0 || uint64_t(n) > limit)
        throw std::runtime_error("missing or oversized asset");
    Bytes b(static_cast<size_t>(n));
    if (f.seekg(0); !f.read(reinterpret_cast<char*>(b.data()), n))
        throw std::runtime_error("incomplete asset");
    return b;
}
inline std::filesystem::path asset(const std::filesystem::path& root, const std::filesystem::path& ref) {
    if (ref.empty() || ref.has_root_path() || ref.native().find_first_of(L":\0", 0, 2) != std::wstring::npos)
        throw std::runtime_error("invalid asset path");
    auto file = std::filesystem::canonical(root / ref), rel = file.lexically_relative(std::filesystem::canonical(root));
    if (rel.empty() || *rel.begin() == L".." || !std::filesystem::is_regular_file(file))
        throw std::runtime_error("asset outside model directory");
    return file;
}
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
inline Mesh parse_pmx(std::span<const uint8_t> data, const std::filesystem::path& root) {
    auto req = [](bool ok) { (void)(!ok && (throw std::runtime_error("invalid or unsupported PMX resource"), 0)); };
    auto take = [&](size_t n) { return req(n <= data.size()), std::exchange(data, data.subspan(n)).first(n); };
    auto get = [&]<class T>() {
        T v;
        return memcpy(&v, take(sizeof(T)).data(), sizeof(T)), v;
    };
    auto count = [&](unsigned mx) {
        const unsigned n = get.operator()<unsigned>();
        return req(n <= mx), n;
    };
    auto skip_str = [&] { take(count(1 << 24)); };
    req(!memcmp(take(4).data(), "PMX ", 4));
    const float ver = get.operator()<float>();
    req((ver == 2.f || ver == 2.1f) && get.operator()<uint8_t>() == 8);
    auto hdr = take(8);
    req(hdr[0] <= 1 && hdr[1] <= 4);
    for (auto w : hdr.subspan(2))
        req(w == 1 || w == 2 || w == 4);
    for (int i = 0; i < 4; ++i)
        skip_str();
    Mesh mesh;
    const unsigned n = count(1000000);
    req(n && n <= data.size() / sizeof(Vertex)), mesh.vertices.reserve(n);
    float lo[3]{1e9f, 1e9f, 1e9f}, hi[3]{-1e9f, -1e9f, -1e9f};
    for (unsigned i = 0; i < n; ++i) {
        const auto v = get.operator()<Vertex>();
        const float cs[]{v.x, v.y, v.z, v.nx, v.ny, v.nz, v.u, v.v};
        for (float f : cs)
            req(std::isfinite(f) && std::abs(f) < 1e8f);
        for (int k = 0; k < 3; ++k)
            lo[k] = std::min(lo[k], cs[k]), hi[k] = std::max(hi[k], cs[k]);
        mesh.vertices.push_back(v), take(16 * hdr[1]);
        const int b = hdr[5], weights[]{b, 2 * b + 4, 4 * b + 16, 2 * b + 40, 4 * b + 16};
        const auto m = get.operator()<uint8_t>();
        req(m < std::size(weights)), take(weights[m] + 4);
    }
    const float d = std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]});
    req(d > 1e-6f), mesh.half_width = (hi[0] - lo[0]) / d, mesh.half_height = (hi[1] - lo[1]) / d;
    for (auto& v : mesh.vertices)
        v.x = (2 * v.x - lo[0] - hi[0]) / d, v.y = (2 * v.y - lo[1] - hi[1]) / d, v.z = (2 * v.z - lo[2] - hi[2]) / d;
    const unsigned cnt = count(6000000);
    req(cnt && cnt % 3 == 0 && cnt <= data.size() / hdr[2]), mesh.indices.reserve(cnt);
    for (unsigned i = 0; i < cnt; ++i) {
        const unsigned idx = hdr[2] == 1   ? get.operator()<uint8_t>()
                             : hdr[2] == 2 ? get.operator()<uint16_t>()
                                           : get.operator()<unsigned>();
        req(idx < n), mesh.indices.push_back(idx);
    }
    const unsigned texs = count(1024);
    for (unsigned i = 0; i < texs; ++i) {
        auto t = take(count(32766));
        req(!t.empty());
        std::wstring out;
        if (hdr[0]) {
            out.resize(t.size());
            const int len = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, reinterpret_cast<const char*>(t.data()),
                                                int(t.size()), out.data(), int(out.size()));
            req(len > 0), out.resize(len);
        } else
            req(t.size() % 2 == 0), out.resize(t.size() / 2), memcpy(out.data(), t.data(), t.size());
        req(out.find(L'\0') == out.npos), mesh.textures.emplace_back(std::move(out));
    }
    const unsigned parts = count(4096);
    unsigned rem = cnt;
    for (unsigned i = 0; i < parts; ++i) {
        skip_str(), skip_str();
        Material m{};
        for (auto& c : m.color)
            c = get.operator()<float>(), req(std::isfinite(c)), c = std::clamp(c, 0.f, 1.f);
        take(28), m.double_sided = (get.operator()<uint8_t>() & 1) != 0, take(20);
        m.texture = hdr[3] == 1   ? get.operator()<int8_t>()
                    : hdr[3] == 2 ? get.operator()<int16_t>()
                                  : get.operator()<int>();
        req(m.texture >= -1 && m.texture < int(texs)), take(hdr[3] + 1);
        const auto sh = get.operator()<uint8_t>();
        req(sh <= 1), take(sh ? 1 : hdr[3]), skip_str();
        m.count = count(rem), req(m.count % 3 == 0), rem -= m.count, mesh.materials.push_back(m);
    }
    req(!rem);
    std::vector<bool> used(texs);
    for (const auto& m : mesh.materials)
        (void)(m.count && m.color[3] > 0 && m.texture >= 0 && !used[m.texture] &&
               (mesh.textures[m.texture] = asset(root, mesh.textures[m.texture]), used[m.texture] = true));
    return mesh;
}
} // namespace gd::characters

namespace gd::backgrounds {
inline constexpr std::array difficulty_keys{L"GameplayBasic",  L"GameplayAdvanced",    L"GameplayExtreme",
                                            L"GameplayMaster", L"GameplayRookieBasic", L"GameplayRookieAdvanced"};
struct Paths {
    std::wstring songs, gameplay, result;
    std::array<std::wstring, difficulty_keys.size()> overrides;
    const std::wstring& for_chart(unsigned lvl, bool rookie) const {
        const auto& p = lvl >= (rookie ? 2u : 4u) ? gameplay : overrides[rookie ? lvl + 4 : lvl];
        return p.empty() ? gameplay : p;
    }
    bool enabled() const {
        return !songs.empty() || !gameplay.empty() || !result.empty() ||
               std::any_of(overrides.begin(), overrides.end(), [](const auto& p) { return !p.empty(); });
    }
};
enum class Kind { Invalid, Image, Video };
inline constexpr auto kind = [](std::wstring_view path) {
    if (path.empty() || path.size() >= 32767 || path.find_first_of(L"\r\n\"") != path.npos ||
        !std::filesystem::path(path).is_absolute())
        return Kind::Invalid;
    return characters::has_extension(path, characters::image_extensions)   ? Kind::Image
           : characters::has_extension(path, characters::video_extensions) ? Kind::Video
                                                                           : Kind::Invalid;
};
} // namespace gd::backgrounds

namespace gd::notes {
inline constexpr std::array hit_effect_keys{L"GuitarHitEffect", L"DrumHitEffect"};
inline constexpr std::array guitar_keys{L"GuitarRed",    L"GuitarGreen",  L"GuitarBlue",
                                        L"GuitarYellow", L"GuitarPurple", L"GuitarOpen"};
inline constexpr std::array drum_keys{L"DrumLeftCymbal", L"DrumHiHat",    L"DrumLeftPedal",
                                      L"DrumSnare",      L"DrumHighTom",  L"DrumBassPedal",
                                      L"DrumLowTom",     L"DrumFloorTom", L"DrumRightCymbal"};
struct Paths {
    std::array<std::wstring, guitar_keys.size()> guitar{};
    std::array<std::wstring, drum_keys.size()> drum{};
    bool guitar_enabled() const {
        return std::any_of(guitar.begin(), guitar.end(), [](const auto& p) { return !p.empty(); });
    }
    bool drum_enabled() const {
        return std::any_of(drum.begin(), drum.end(), [](const auto& p) { return !p.empty(); });
    }
    bool enabled() const {
        return guitar_enabled() || drum_enabled();
    }
};
enum class Kind { Original, Image, Invalid };
inline constexpr auto kind = [](std::wstring_view path) {
    return path.empty() ? Kind::Original
           : (path.size() >= 32767 || path.find_first_of(L"\r\n\"") != path.npos ||
              !std::filesystem::path(path).is_absolute())
               ? Kind::Invalid
           : characters::has_extension(path, characters::image_extensions) ? Kind::Image
                                                                           : Kind::Invalid;
};
} // namespace gd::notes

namespace gd::shutters {
inline constexpr std::array keys{L"Board",        L"Hidden", L"Sudden",     L"Guitar",    L"GuitarHidden",
                                 L"GuitarSudden", L"Drum",   L"DrumHidden", L"DrumSudden"};
enum Slot : size_t {
    SharedBoard,
    SharedHidden,
    SharedSudden,
    GuitarBoard,
    GuitarHidden,
    GuitarSudden,
    DrumBoard,
    DrumHidden,
    DrumSudden
};
struct Paths {
    std::array<std::wstring, keys.size()> values{};
    const std::wstring& resolve(bool drum, bool sudden) const {
        const auto& specific =
            values[drum ? (sudden ? DrumSudden : DrumHidden) : (sudden ? GuitarSudden : GuitarHidden)];
        if (!specific.empty())
            return specific;
        const auto& inst = values[drum ? DrumBoard : GuitarBoard];
        if (!inst.empty())
            return inst;
        const auto& dir = values[sudden ? SharedSudden : SharedHidden];
        return !dir.empty() ? dir : values[SharedBoard];
    }
    bool enabled() const {
        return std::any_of(values.begin(), values.end(), [](const auto& p) { return !p.empty(); });
    }
};
using Kind = backgrounds::Kind;
inline constexpr auto kind = backgrounds::kind;
} // namespace gd::shutters

namespace gd::navigation {
enum Key : unsigned {
    Left = 1,
    Right = 2,
    Accept = 4,
    Back = 8,
    Up = 16,
    Down = 32,
    PreviousTab = 64,
    NextTab = 128,
    ExitChord = 256,
    VolumeKey = 1024,
    Restart = 2048,
    EndSong = 4096
};
struct BindingSpec {
    Key action;
    const wchar_t *name, *fallback;
};
inline constexpr BindingSpec bindings[]{
    {Left, L"KeyLeft", L"Left"},     {Right, L"KeyRight", L"Right"},      {Up, L"KeyUp", L"Up"},
    {Down, L"KeyDown", L"Down"},     {Accept, L"KeyAccept", L"Enter"},    {Back, L"KeyBack", L"Backspace"},
    {VolumeKey, L"KeyVolume", L"V"}, {ExitChord, L"PremiumExit", L"S+H"}, {Restart, L"KeyRestart", L"R+T"},
    {EndSong, L"KeyEndSong", L"J+K"}};
inline constexpr std::pair<int, const wchar_t*> named_keys[]{
    {VK_LEFT, L"Left"},     {VK_RIGHT, L"Right"},    {VK_UP, L"Up"},        {VK_DOWN, L"Down"},
    {VK_RETURN, L"Enter"},  {VK_BACK, L"Backspace"}, {VK_SHIFT, L"Shift"},  {VK_SPACE, L"Space"},
    {VK_HOME, L"Home"},     {VK_END, L"End"},        {VK_PRIOR, L"PageUp"}, {VK_NEXT, L"PageDown"},
    {VK_INSERT, L"Insert"}, {VK_DELETE, L"Delete"},  {VK_TAB, L"Tab"}};
inline constexpr auto key_name = [](int code) -> std::wstring {
    if (code >= VK_F1 && code <= VK_F12)
        return L"F" + std::to_wstring(code - VK_F1 + 1);
    const auto* it =
        std::find_if(std::begin(named_keys), std::end(named_keys), [&](auto p) { return p.first == code; });
    return it != std::end(named_keys) ? it->second : std::wstring(1, wchar_t(code));
};
inline constexpr auto key_code = [](std::wstring_view tok) {
    if (tok.size() == 1) {
        const auto c = tok.front();
        return (c >= L'a' && c <= L'z')                                 ? c - L'a' + 'A'
               : ((c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9')) ? c
                                                                        : 0;
    }
    const std::wstring n(tok);
    for (auto [vk, lbl] : named_keys)
        if (!_wcsicmp(lbl, n.c_str()))
            return vk;
    for (int i = VK_F1; i <= VK_F12; ++i)
        if (!_wcsicmp(key_name(i).c_str(), n.c_str()))
            return i;
    return 0;
};
struct Binding {
    int first = 0, second = 0;
    bool conflicts(Binding o) const {
        return first && o.first &&
               ((second && o.second)
                    ? ((first == o.first && second == o.second) || (first == o.second && second == o.first))
                    : (first == o.first || first == o.second || second == o.first));
    }
    std::wstring label() const {
        return !first ? L"Off" : second ? key_name(first) + L"+" + key_name(second) : key_name(first);
    }
};
inline constexpr auto parse_binding = [](std::wstring_view val) {
    const auto sep = val.find(L'+');
    const int a = key_code(val.substr(0, sep)), b = sep == val.npos ? 0 : key_code(val.substr(sep + 1));
    return (!a || sep == val.npos) ? Binding{a} : (b && b != a ? Binding{a, b} : Binding{});
};
struct KeyMap {
    std::array<Binding, std::size(bindings)> values{};
    Binding operator[](Key k) const {
        for (size_t i = 0; i < values.size(); ++i)
            if (bindings[i].action == k)
                return values[i];
        return {};
    }
    template <class F> unsigned sample(F down) const {
        unsigned r = 0;
        for (size_t i = 0; i < values.size(); ++i)
            (void)(values[i].first && down(values[i].first) && (!values[i].second || down(values[i].second)) &&
                   (r |= bindings[i].action));
        return r;
    }
};
} // namespace gd::navigation
