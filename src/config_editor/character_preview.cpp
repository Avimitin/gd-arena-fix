#include "character_preview.h"
#include "../model_assets.h"
#include <windows.h>
#include "../live2d_fit.h"
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <wincodec.h>
#include <wincrypt.h>
#include <wrl/client.h>
#include <numeric>
#include <memory>
extern "C" {
#include <PurismCore.h>
}

namespace editor {
namespace {
using namespace gd::characters;
using Microsoft::WRL::ComPtr;
using winrt::check_hresult;
namespace fs = std::filesystem;
constexpr int width = 576, height = 1024;
// Placement 6 in the game's character table uses the 1080 x 1920
// left portrait surface. See the camera references in docs/development.md.
struct Camera {
    float x, y, zoom;
    float horizontal() const {
        return 2 * zoom * (1920.f / 1080);
    }
    float vertical() const {
        return 2 * zoom;
    }
    float centerX() const {
        return x / 540 - 1;
    }
    float centerY() const {
        return 1 - y / 960;
    }
};
constexpr Camera cameras[]{{500, 1700, 1.3f}, {500, 1300, 1.2f}, {625, 1700, 1.f}};
static_assert(std::size(cameras) == std::size(names));
void check(bool ok) {
    if (!ok)
        throw std::runtime_error("Invalid preview data");
}
struct Texture {
    unsigned w = 0, h = 0;
    Bytes pixels;
    // WIC lacks a default TGA decoder. MMD packs often use RLE true-color
    // maps with the first scanline at the bottom and a zero attribute count.
    void tga(const Bytes& data, TextureBudget& budget) {
        check(data.size() >= 18 && data[1] == 0 && (data[2] == 2 || data[2] == 10) &&
              (data[16] == 24 || data[16] == 32) && !(data[17] & 0xc0));
        const unsigned cols = data[12] + 256u * data[13], rows = data[14] + 256u * data[15];
        w = cols;
        h = rows;
        budget.fit(w, h);
        pixels.resize(w * h * 4);
        const unsigned stride = data[16] / 8;
        size_t pos = 18 + data[0];
        unsigned index = 0;
        while (index < cols * rows) {
            check(pos < data.size());
            unsigned packet = data[2] == 10 ? data[pos++] : 0;
            const unsigned n = (packet & 127) + 1;
            check(n <= cols * rows - index && pos + stride * ((packet & 128) ? 1 : n) <= data.size());
            for (unsigned j = 0; j < n; ++j, ++index) {
                unsigned x = index % cols, y = index / cols;
                if (data[17] & 16)
                    x = cols - 1 - x;
                if (!(data[17] & 32))
                    y = rows - 1 - y;
                auto src = data.data() + pos;
                auto dst = pixels.data() + 4 * ((y * h / rows) * w + x * w / cols);
                dst[0] = src[2];
                dst[1] = src[1];
                dst[2] = src[0];
                dst[3] = stride == 4 ? src[3] : 255;
                if (!(packet & 128))
                    pos += stride;
            }
            if (packet & 128)
                pos += stride;
        }
    }
    void load(IWICImagingFactory* wic, const fs::path& path, TextureBudget& budget, size_t& remaining) {
        auto data = read_file(path, remaining);
        remaining -= data.size();
        if (!_wcsicmp(path.extension().c_str(), L".tga"))
            return tga(data, budget);
        ComPtr<IWICStream> stream;
        check_hresult(wic->CreateStream(&stream));
        check_hresult(stream->InitializeFromMemory(data.data(), DWORD(data.size())));
        ComPtr<IWICBitmapDecoder> decoder;
        check_hresult(wic->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder));
        ComPtr<IWICBitmapFrameDecode> frame;
        check_hresult(decoder->GetFrame(0, &frame));
        check_hresult(frame->GetSize(&w, &h));
        budget.fit(w, h);
        ComPtr<IWICBitmapScaler> scaler;
        check_hresult(wic->CreateBitmapScaler(&scaler));
        check_hresult(scaler->Initialize(frame.Get(), w, h, WICBitmapInterpolationModeLinear));
        ComPtr<IWICFormatConverter> convert;
        check_hresult(wic->CreateFormatConverter(&convert));
        check_hresult(convert->Initialize(scaler.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr,
                                          0, WICBitmapPaletteTypeCustom));
        pixels.resize(w * h * 4);
        check_hresult(convert->CopyPixels(nullptr, w * 4, UINT(pixels.size()), pixels.data()));
    }
};
struct Point {
    float x, y, z, u, v;
};
struct Color {
    float r = 0, g = 0, b = 0, a = 0;
};
struct DrawOptions {
    int flags = 0;
    bool drawMask = false, clipped = false, cullCCW = false;
};
// One bounded software render per file change. Panning and zooming only
// transform this transparent image in the editor, without a second D3D device.
struct Canvas {
    std::vector<Color> color = std::vector<Color>(width * height);
    std::vector<float> depth, mask;
    size_t work = 160000000;
    void triangle(Point a, Point b, Point c, const Texture* tex, Color tint, DrawOptions options) {
        const auto [flags, drawMask, clipped, cullCCW] = options;
        auto validate = [](Point p) {
            check(std::abs(p.x) < 1e6f && std::abs(p.y) < 1e6f && std::abs(p.u) < 1e8f && std::abs(p.v) < 1e8f);
        };
        validate(a);
        validate(b);
        validate(c);
        float bx = b.x - a.x, by = b.y - a.y, cx = c.x - a.x, cy = c.y - a.y, det = bx * cy - by * cx;
        // Screen Y points down. Match D3DCULL_CCW in the game's PMX pass
        // so inside-out outline shells don't cover the face and hair.
        if ((cullCCW && det < 0) || std::abs(det) < 1e-6f)
            return;
        int x0 = std::max(0, int(std::min({a.x, b.x, c.x}))), x1 = std::min(width, int(std::max({a.x, b.x, c.x})) + 1);
        int y0 = std::max(0, int(std::min({a.y, b.y, c.y}))), y1 = std::min(height, int(std::max({a.y, b.y, c.y})) + 1);
        if (x1 <= x0 || y1 <= y0)
            return;
        const unsigned area = (x1 - x0) * (y1 - y0);
        check(work >= area);
        work -= area;
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x) {
                const float dx = x + .5f - a.x, dy = y + .5f - a.y;
                float j = (dx * cy - dy * cx) / det, k = (dy * bx - dx * by) / det, i = 1 - j - k;
                if (i < 0 || j < 0 || k < 0)
                    continue;
                const int n = y * width + x;
                const float z = a.z * i + b.z * j + c.z * k;
                if (!depth.empty() && z > depth[n])
                    continue;
                auto src = tint;
                if (tex) {
                    float u = a.u * i + b.u * j + c.u * k, v = a.v * i + b.v * j + c.v * k;
                    auto ix = std::min(unsigned((u - std::floor(u)) * tex->w), tex->w - 1);
                    auto iy = std::min(unsigned((v - std::floor(v)) * tex->h), tex->h - 1);
                    const auto p = &tex->pixels[4 * (iy * tex->w + ix)];
                    src.r *= p[0] / 255.f;
                    src.g *= p[1] / 255.f;
                    src.b *= p[2] / 255.f;
                    src.a *= p[3] / 255.f;
                }
                if (drawMask) {
                    mask[n] += src.a * (1 - mask[n]);
                    continue;
                }
                if (clipped)
                    src.a *= flags & csmIsInvertedMask ? 1 - mask[n] : mask[n];
                if (!depth.empty()) {
                    if (src.a <= 32.f / 255)
                        continue;
                    depth[n] = z;
                }
                auto& dst = color[n];
                auto blend = [&](float s, float d) {
                    if (flags & csmBlendAdditive)
                        return std::min(1.f, d + s * src.a);
                    if (flags & csmBlendMultiplicative)
                        return d * (1 - src.a + s * src.a);
                    return s * src.a + d * (1 - src.a);
                };
                dst.r = blend(src.r, dst.r);
                dst.g = blend(src.g, dst.g);
                dst.b = blend(src.b, dst.b);
                if (!(flags & (csmBlendAdditive | csmBlendMultiplicative)))
                    dst.a += src.a * (1 - dst.a);
            }
    }
    std::wstring png(IWICImagingFactory* wic) const {
        Bytes rgba(width * height * 4);
        auto p = rgba.data();
        bool visible = false;
        for (auto c : color) {
            float f = c.a > 0 ? 255.f / c.a : 0;
            for (float channel : {c.b, c.g, c.r})
                *p++ = uint8_t(std::clamp(channel * f + .5f, 0.f, 255.f));
            *p++ = uint8_t(c.a * 255 + .5f);
            visible |= c.a > .01f;
        }
        check(visible);
        ComPtr<IStream> stream;
        check_hresult(CreateStreamOnHGlobal(nullptr, TRUE, &stream));
        ComPtr<IWICBitmapEncoder> encoder;
        check_hresult(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder));
        check_hresult(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache));
        ComPtr<IWICBitmapFrameEncode> frame;
        check_hresult(encoder->CreateNewFrame(&frame, nullptr));
        check_hresult(frame->Initialize(nullptr));
        check_hresult(frame->SetSize(width, height));
        auto fmt = GUID_WICPixelFormat32bppBGRA;
        check_hresult(frame->SetPixelFormat(&fmt));
        check(fmt == GUID_WICPixelFormat32bppBGRA);
        check_hresult(frame->WritePixels(height, width * 4, UINT(rgba.size()), rgba.data()));
        check_hresult(frame->Commit());
        check_hresult(encoder->Commit());
        STATSTG stat{};
        check_hresult(stream->Stat(&stat, STATFLAG_NONAME));
        check(stat.cbSize.QuadPart > 0 && stat.cbSize.QuadPart < 4 << 20);
        Bytes bytes(stat.cbSize.LowPart);
        check_hresult(stream->Seek({}, STREAM_SEEK_SET, nullptr));
        ULONG got = 0;
        check_hresult(stream->Read(bytes.data(), ULONG(bytes.size()), &got));
        check(got == bytes.size());
        DWORD count = 0;
        constexpr DWORD format = CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF;
        check(CryptBinaryToStringW(bytes.data(), got, format, nullptr, &count) != 0);
        std::wstring out(count, 0);
        check(CryptBinaryToStringW(bytes.data(), got, format, out.data(), &count) != 0);
        out.resize(count);
        return out;
    }
};

void pmx(Canvas& canvas, IWICImagingFactory* wic, const fs::path& path, Camera camera) {
    auto mesh = parse_pmx(read_file(path, 128 << 20), path.parent_path());
    PmxFrame f(mesh.half_width, mesh.half_height, camera.horizontal(), camera.vertical(), camera.centerX(),
               camera.centerY());
    canvas.depth.assign(width * height, 2.f);
    std::vector<Texture> textures(mesh.textures.size());
    size_t remaining = 128 << 20;
    TextureBudget budget;
    auto point = [&](unsigned idx) {
        auto v = mesh.vertices[mesh.indices[idx]];
        return Point{(1 + v.x * f.sx + f.x) * width / 2, (1 - v.y * f.sy - f.y) * height / 2, v.z, v.u, v.v};
    };
    unsigned offset = 0;
    for (auto& part : mesh.materials) {
        auto c = part.color;
        if (part.count && c[3] > 0) {
            auto tex = part.texture >= 0 ? &textures[part.texture] : nullptr;
            if (tex && tex->pixels.empty())
                tex->load(wic, mesh.textures[part.texture], budget, remaining);
            for (unsigned i = offset; i < offset + part.count; i += 3)
                canvas.triangle(point(i), point(i + 1), point(i + 2), tex, {c[0], c[1], c[2], c[3]},
                                {.cullCCW = !part.double_sided});
        }
        offset += part.count;
    }
}

void live(Canvas& canvas, IWICImagingFactory* wic, const fs::path& path, Camera camera, Portrait& result) {
    using namespace winrt::Windows::Data::Json;
    auto json = read_file(path, 4 << 20);
    std::string_view text(reinterpret_cast<const char*>(json.data()), json.size());
    if (text.starts_with("\xef\xbb\xbf"))
        text.remove_prefix(3);
    auto manifest = JsonObject::Parse(winrt::to_hstring(text));
    check(manifest.GetNamedNumber(L"Version") == 3);
    auto refs = manifest.GetNamedObject(L"FileReferences");
    auto files = refs.GetNamedArray(L"Textures");
    check(files.Size() > 0 && files.Size() <= 16);
    auto bytes = read_file(asset(path.parent_path(), refs.GetNamedString(L"Moc").c_str()), 64 << 20);
    check(bytes.size() >= 1920 && !memcmp(bytes.data(), "MOC3", 4) && bytes[4] >= 1 && bytes[4] <= 5 && !bytes[5]);
    using Aligned = std::unique_ptr<void, decltype(&_aligned_free)>;
    unsigned size = unsigned(bytes.size());
    Aligned data(_aligned_malloc(size, csmAlignofMoc), _aligned_free);
    check(bool(data));
    memcpy(data.get(), bytes.data(), size);
    check(csmHasMocConsistency(data.get(), size) != 0);
    auto moc = csmReviveMocInPlace(data.get(), size);
    check(moc != nullptr);
    unsigned length = csmGetSizeofModel(moc);
    check(length && length <= 128 << 20);
    Aligned storage(_aligned_malloc(length, csmAlignofModel), _aligned_free);
    check(bool(storage));
    auto model = csmInitializeModelInPlace(moc, storage.get(), length);
    check(model != nullptr);
    csmUpdateModel(model);
    auto count = csmGetDrawableCount(model);
    check(count > 0 && count <= 65536);
    auto visible = csmGetDrawableDynamicFlags(model);
    auto flags = csmGetDrawableConstantFlags(model);
    auto opacity = csmGetDrawableOpacities(model);
    auto indices = csmGetDrawableIndices(model);
    auto sizes = csmGetDrawableIndexCounts(model);
    auto vertices = csmGetDrawableVertexPositions(model);
    auto counts = csmGetDrawableVertexCounts(model);
    auto uv = csmGetDrawableVertexUvs(model);
    auto maps = csmGetDrawableTextureIndices(model);
    auto order = csmGetDrawableRenderOrders(model);
    auto masks = csmGetDrawableMasks(model);
    auto maskCounts = csmGetDrawableMaskCounts(model);
    std::vector<int> ids(count);
    std::iota(ids.begin(), ids.end(), 0);
    std::stable_sort(ids.begin(), ids.end(), [&](int a, int b) { return order[a] < order[b]; });
    TextureBudget budget;
    size_t remaining = (192 << 20) - size;
    std::vector<Texture> textures(files.Size());
    for (unsigned i = 0; i < files.Size(); ++i)
        textures[i].load(wic, asset(path.parent_path(), files.GetStringAt(i).c_str()), budget, remaining);
    csmVector2 dims{}, origin{};
    float ppu = 0;
    csmReadCanvasInfo(model, &dims, &origin, &ppu);
    check(dims.X > 0 && dims.Y > 0 && ppu > 0);
    // The game initializes both axes to one unit per canvas width.
    float scale = ppu / dims.X;
    if (manifest.HasKey(L"Layout")) {
        auto layout = manifest.GetNamedObject(L"Layout");
        if (layout.HasKey(L"Height"))
            scale = float(layout.GetNamedNumber(L"Height")) * ppu / dims.Y;
        if (layout.HasKey(L"Width"))
            scale = float(layout.GetNamedNumber(L"Width")) * ppu / dims.X;
    }
    check(scale > 0 && std::isfinite(scale));
    float view[16]{camera.horizontal(), 0, 0, 0, 0, camera.vertical(), 0, 0, 0, 0, 1, 0, camera.centerX(),
                   camera.centerY(),    0, 1};
    // Rasterize the complete pose even when Auto Fit is off. Inverting the
    // fitted camera in CSS lets a user zoom back out without losing pixels.
    {
        float local[16]{scale, 0, 0, 0, 0, scale, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        Framing framing;
        std::vector<const float*> xy(count);
        static_assert(sizeof(csmVector2) == sizeof(float) * 2);
        for (int i = 0; i < count; ++i)
            xy[i] = reinterpret_cast<const float*>(vertices[i]);
        check(framing.measure({count, visible, opacity, counts, xy.data()}, local, view));
        framing.apply(view);
        result.nativeScale = 1.f / framing.scale;
        result.nativeX = (camera.centerX() - view[12] * result.nativeScale) * 50;
        result.nativeY = (view[13] * result.nativeScale - camera.centerY()) * 50;
        check(std::isfinite(result.nativeX) && std::isfinite(result.nativeY) && result.nativeScale < 10000);
    }
    size_t triangles = 4000000;
    auto draw = [&](int id, bool mask) {
        check(id >= 0 && id < count && sizes[id] >= 0 && sizes[id] % 3 == 0 && size_t(sizes[id] / 3) <= triangles);
        triangles -= sizes[id] / 3;
        if (!sizes[id])
            return;
        check(unsigned(maps[id]) < textures.size() && std::isfinite(opacity[id]));
        auto point = [&](int j) {
            auto k = indices[id][j];
            check(k < counts[id]);
            auto p = vertices[id][k], t = uv[id][k];
            return Point{(1 + view[12] + p.X * scale * view[0]) * width / 2,
                         (1 - view[13] - p.Y * scale * view[5]) * height / 2, 0, t.X, 1 - t.Y};
        };
        for (int j = 0; j < sizes[id]; j += 3)
            canvas.triangle(point(j), point(j + 1), point(j + 2), &textures[maps[id]],
                            {1, 1, 1, mask ? 1.f : std::clamp(opacity[id], 0.f, 1.f)},
                            {.flags = flags[id], .drawMask = mask, .clipped = maskCounts[id] > 0});
    };
    int last = -1;
    for (int i : ids) {
        if (!(visible[i] & csmIsVisible) || !(opacity[i] > 0))
            continue;
        int n = maskCounts[i];
        check(n >= 0 && n <= count);
        if (n && (last < 0 || maskCounts[last] != n || !std::equal(masks[i], masks[i] + n, masks[last]))) {
            check(canvas.work >= width * height / 8);
            canvas.work -= width * height / 8;
            canvas.mask.assign(width * height, 0);
            for (int j = 0; j < n; ++j)
                draw(masks[i][j], true);
            last = i;
        }
        draw(i, false);
    }
}
} // namespace
Portrait character_preview(const fs::path& path, unsigned slot) {
    check(slot < std::size(cameras));
    winrt::init_apartment();
    struct Cleanup {
        ~Cleanup() {
            winrt::uninit_apartment();
        }
    } cleanup;
    ComPtr<IWICImagingFactory> wic;
    check_hresult(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)));
    Canvas canvas;
    Portrait result;
    switch (kind(path.native())) {
    case Kind::Pmx:
        pmx(canvas, wic.Get(), path, cameras[slot]);
        break;
    case Kind::Live2D:
        live(canvas, wic.Get(), path, cameras[slot], result);
        break;
    default:
        throw std::runtime_error("Unsupported model type");
    }
    result.png = canvas.png(wic.Get());
    return result;
}
} // namespace editor
