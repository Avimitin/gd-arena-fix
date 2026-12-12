#include "characters.h"

#include <algorithm>
#include <cmath>
#include <wrl/client.h>

namespace gd::characters {
namespace fs = std::filesystem;
// D3DX9 is loaded dynamically so installations without the optional
// runtime can still use native models and Live2D.
namespace {
HMODULE d3dx() {
    static auto library = LoadLibraryExW(L"d3dx9_43.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    return library;
}
struct ImageInfo {
    UINT width, height, depth, levels;
    D3DFORMAT format;
    D3DRESOURCETYPE type;
    int imageFormat;
};
using GetInfo = HRESULT(WINAPI*)(const void*, UINT, ImageInfo*);
} // namespace
void TextureBudget::inspect_pmx(const Bytes& data, unsigned& width, unsigned& height) {
    static auto info = d3dx() ? reinterpret_cast<GetInfo>(
                                    reinterpret_cast<void*>(GetProcAddress(d3dx(), "D3DXGetImageInfoFromFileInMemory")))
                              : nullptr;
    ImageInfo image{};
    if (!info || data.empty() || data.size() > UINT_MAX || FAILED(info(data.data(), UINT(data.size()), &image)) ||
        image.type != D3DRTYPE_TEXTURE)
        throw std::runtime_error("unavailable D3DX9 or unsupported diffuse texture");
    width = image.width;
    height = image.height;
    fit(width, height);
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
namespace {
using Microsoft::WRL::ComPtr;
using Texture = ComPtr<IDirect3DTexture9>;
using LoadTexture = HRESULT(WINAPI*)(IDirect3DDevice9*, const void*, UINT, UINT, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL,
                                     DWORD, DWORD, D3DCOLOR, void*, void*, IDirect3DTexture9**);
struct Model {
    Mesh mesh;
    std::vector<Texture> textures;
    ComPtr<IDirect3DVertexBuffer9> vertices;
    ComPtr<IDirect3DIndexBuffer9> indices;
    UINT vertex_count{};
    bool failed = false;
    template <class Buffer, class T> static void upload(Buffer* buffer, std::vector<T>& input) {
        void* dest = nullptr;
        require(SUCCEEDED(buffer->Lock(0, 0, &dest, 0)));
        memcpy(dest, input.data(), input.size() * sizeof(T));
        require(SUCCEEDED(buffer->Unlock()));
        std::vector<T>().swap(input);
    }
    void load(IDirect3DDevice9* d, const fs::path& file) {
        mesh = parse_pmx(read_file(file, 128 << 20), file.parent_path());
        textures.resize(mesh.textures.size());
        static auto library = d3dx();
        static auto create = library ? reinterpret_cast<LoadTexture>(reinterpret_cast<void*>(
                                           GetProcAddress(library, "D3DXCreateTextureFromFileInMemoryEx")))
                                     : nullptr;
        size_t remaining = 128 << 20;
        TextureBudget budget;
        for (const auto& part : mesh.materials) {
            if (part.texture < 0 || part.color[3] == 0 || !part.count || textures[part.texture])
                continue;
            require(create != nullptr);
            auto data = read_file(mesh.textures[part.texture], remaining);
            remaining -= data.size();
            UINT width, height;
            budget.inspect_pmx(data, width, height);
            require(
                SUCCEEDED(create(d, data.data(), unsigned(data.size()), width, height, 1, 0, D3DFMT_A8R8G8B8,
                                 D3DPOOL_DEFAULT, UINT(-1), UINT(-1), 0, nullptr, nullptr, &textures[part.texture])));
        }
        vertex_count = UINT(mesh.vertices.size());
        require(SUCCEEDED(d->CreateVertexBuffer(UINT(vertex_count * sizeof(Vertex)), D3DUSAGE_WRITEONLY,
                                                D3DFVF_XYZ | D3DFVF_NORMAL | D3DFVF_TEX1, D3DPOOL_DEFAULT, &vertices,
                                                nullptr)));
        require(SUCCEEDED(d->CreateIndexBuffer(UINT(mesh.indices.size() * sizeof(unsigned)), D3DUSAGE_WRITEONLY,
                                               D3DFMT_INDEX32, D3DPOOL_DEFAULT, &indices, nullptr)));
        upload(vertices.Get(), mesh.vertices);
        upload(indices.Get(), mesh.indices);
    }
};
Model models[std::size(names)];
ComPtr<IDirect3DSurface9> depth;
struct Restore {
    IDirect3DDevice9* d;
    ComPtr<IDirect3DStateBlock9> state;
    ComPtr<IDirect3DSurface9> old;
    explicit Restore(IDirect3DDevice9* device) : d(device) {
        require(SUCCEEDED(d->CreateStateBlock(D3DSBT_ALL, &state)));
        d->GetDepthStencilSurface(&old);
    }
    ~Restore() {
        d->SetDepthStencilSurface(old.Get());
        state->Apply();
    }
};

bool render(IDirect3DDevice9* d, const Model& model, const float* m) {
    D3DVIEWPORT9 vp{};
    if (FAILED(d->GetViewport(&vp)) || !vp.Width || !vp.Height)
        return false;
    D3DSURFACE_DESC desc{};
    ComPtr<IDirect3DSurface9> rt;
    if (FAILED(d->GetRenderTarget(0, &rt)) || FAILED(rt->GetDesc(&desc)))
        return false;
    if (uint64_t(desc.Width) * desc.Height > 4096u * 4096u || desc.MultiSampleType != D3DMULTISAMPLE_NONE)
        return false;
    D3DSURFACE_DESC prev{};
    if (!depth || FAILED(depth->GetDesc(&prev)) || prev.Width != desc.Width || prev.Height != desc.Height ||
        prev.MultiSampleType != desc.MultiSampleType || prev.MultiSampleQuality != desc.MultiSampleQuality) {
        depth.Reset();
        if (FAILED(d->CreateDepthStencilSurface(desc.Width, desc.Height, D3DFMT_D16, desc.MultiSampleType,
                                                desc.MultiSampleQuality, TRUE, &depth, nullptr)))
            return false;
    }
    Restore restore(d);
    if (FAILED(d->SetDepthStencilSurface(depth.Get())) || FAILED(d->Clear(0, nullptr, D3DCLEAR_ZBUFFER, 0, 1, 0)))
        return false;
    d->SetVertexShader(nullptr);
    d->SetPixelShader(nullptr);
    d->SetFVF(D3DFVF_XYZ | D3DFVF_NORMAL | D3DFVF_TEX1);
    if (FAILED(d->SetStreamSource(0, model.vertices.Get(), 0, sizeof(Vertex))) ||
        FAILED(d->SetIndices(model.indices.Get())))
        return false;
    d->SetRenderState(D3DRS_ZENABLE, TRUE);
    d->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
    d->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
    d->SetRenderState(D3DRS_LIGHTING, FALSE);
    d->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    d->SetRenderState(D3DRS_FOGENABLE, FALSE);
    d->SetRenderState(D3DRS_COLORWRITEENABLE, 15);
    d->SetRenderState(D3DRS_ALPHATESTENABLE, TRUE);
    d->SetRenderState(D3DRS_ALPHAREF, 32);
    d->SetRenderState(D3DRS_ALPHAFUNC, D3DCMP_GREATER);
    d->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    d->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
    d->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    d->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    d->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, TRUE);
    d->SetRenderState(D3DRS_BLENDOPALPHA, D3DBLENDOP_ADD);
    d->SetRenderState(D3DRS_SRCBLENDALPHA, D3DBLEND_ONE);
    d->SetRenderState(D3DRS_DESTBLENDALPHA, D3DBLEND_INVSRCALPHA);
    d->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
    d->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    d->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    d->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, 0);
    d->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
    d->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TFACTOR);
    d->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_TEXTURE);
    d->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TFACTOR);
    d->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_TEXTURE);
    d->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    d->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    const float t = float(std::fmod(seconds(), 120.0));
    const float angle = .12f * std::sin(t * 1.5707963f), c = std::cos(angle), s = std::sin(angle);
    D3DMATRIX identity{};
    identity._11 = identity._22 = identity._33 = identity._44 = 1;
    D3DMATRIX world = identity, projection = identity;
    world._11 = c;
    world._13 = -s;
    world._31 = s;
    world._33 = c;
    world._42 = .018f * std::sin(t * 3.1415926f);
    // Native character framing assumes the much smaller Cubism canvas.
    // Fit the normalized mesh in clip space while retaining its aspect
    // ratio, mirroring and the direction of the native placement offset.
    const float extent =
        std::max({std::abs(m[0]) * model.mesh.half_width, std::abs(m[5]) * model.mesh.half_height, 1.f});
    projection._11 = m[0] * .86f / extent;
    projection._22 = m[5] * .86f / extent;
    const float room_x = 1 - std::abs(projection._11) * model.mesh.half_width;
    const float room_y = 1 - std::abs(projection._22) * model.mesh.half_height;
    projection._41 = std::clamp(m[12], -room_x * .6f, room_x * .6f);
    projection._42 = std::clamp(m[13], -room_y * .6f, room_y * .6f);
    projection._33 = .25f;
    projection._43 = .5f;
    d->SetTransform(D3DTS_WORLD, &world);
    d->SetTransform(D3DTS_VIEW, &identity);
    d->SetTransform(D3DTS_PROJECTION, &projection);
    unsigned offset = 0;
    const auto& mesh = model.mesh;
    for (const auto& part : mesh.materials) {
        if (part.count && part.color[3] > 0) {
            auto texture = part.texture < 0 ? nullptr : model.textures[part.texture].Get();
            d->SetTexture(0, texture);
            d->SetRenderState(D3DRS_CULLMODE, part.double_sided ? D3DCULL_NONE : D3DCULL_CCW);
            d->SetRenderState(D3DRS_TEXTUREFACTOR,
                              D3DCOLOR_COLORVALUE(part.color[0], part.color[1], part.color[2], part.color[3]));
            d->SetTextureStageState(0, D3DTSS_COLOROP, texture ? D3DTOP_MODULATE : D3DTOP_SELECTARG1);
            d->SetTextureStageState(0, D3DTSS_ALPHAOP, texture ? D3DTOP_MODULATE : D3DTOP_SELECTARG1);
            if (FAILED(d->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, model.vertex_count, offset, part.count / 3)))
                return false;
        }
        offset += part.count;
    }
    return true;
}
} // namespace
void reset() {
    depth.Reset();
    for (auto& model : models)
        model = {};
}
bool draw_pmx(size_t slot, const float* projection) {
    auto& model = models[slot];
    auto d = device();
    if (!d || model.failed)
        return false;
    try {
        bool first = !model.vertices;
        if (first) {
            log("Characters: %ls preparing PMX", names[slot]);
            model.load(d, config.characters[slot]);
        }
        if (render(d, model, projection)) {
            if (first)
                log("Characters: %ls PMX rendered (%u vertices, projection %.2f %.2f %.2f %.2f)", names[slot],
                    model.vertex_count, projection[0], projection[5], projection[12], projection[13]);
            return true;
        }
    } catch (const std::exception& e) {
        log("Characters: %ls PMX error (%s)", names[slot], e.what());
    } catch (...) {
    }
    model = {};
    depth.Reset();
    model.failed = true;
    log("Characters: %ls PMX load or draw failed, using original", names[slot]);
    return false;
}
} // namespace gd::characters
