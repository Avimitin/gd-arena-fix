#include "characters.h"
#include "live2d_fit.h"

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
using Microsoft::WRL::ComPtr;
void require(bool ok) {
    if (!ok)
        throw std::runtime_error("PMX resource creation failed");
}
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

bool render(IDirect3DDevice9* d, const Model& model, const float* m, Placement placement) {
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
    const PmxFrame frame(model.mesh.half_width, model.mesh.half_height, m[0], m[5], m[12], m[13]);
    projection._11 = frame.sx;
    projection._22 = frame.sy;
    projection._41 = frame.x;
    projection._42 = frame.y;
    placement.apply(&projection._11);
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
        if (render(d, model, projection, config.placement[slot])) {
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
