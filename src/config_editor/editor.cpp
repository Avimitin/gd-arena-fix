#include "model.h"
#include "../live2d_fit.h"
#include "../model_assets.h"
#include "../webp_image.h"
#include <objbase.h>
#include <WebView2.h>
#include <codecapi.h>
#include <commdlg.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <wincodec.h>
#include <wincrypt.h>
#include <wrl.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <nvapi.h>
#include <NvApiDriverSettings.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <future>
#include <memory>
#include <numeric>
#include <sstream>
#include <stdexcept>
extern "C" {
#include <PurismCore.h>
}

#define WHEN(c, ...) ((void)((c) && ((__VA_ARGS__), 1)))
#define FN(sig, ...)                                                                                                   \
    sig {                                                                                                              \
        __VA_ARGS__;                                                                                                   \
    }

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;
using namespace editor;

namespace {
template <class F> struct Defer {
    F f;
    FN(~Defer(), f())
};
struct Portrait {
    std::wstring png;
    float nativeScale = 1, nativeX = 0, nativeY = 0;
};

namespace preview {
using namespace gd::characters;
using winrt::check_hresult;
namespace fs = std::filesystem;
constexpr int width = 576, height = 1024;
struct Camera {
    float x, y, zoom;
};
constexpr Camera cameras[]{{500, 1700, 1.3f}, {500, 1300, 1.2f}, {625, 1700, 1.f}};
static_assert(std::size(cameras) == std::size(names));
FN(void ensure(bool ok), if (!ok) throw std::runtime_error("Invalid preview data"))

struct Texture {
    unsigned w = 0, h = 0;
    Bytes pixels;
    FN(
        void load(IWICImagingFactory* wic, const fs::path& path, TextureBudget& budget, size_t& rem),
        auto data = gd::characters::read_file(path, rem);
        rem -= data.size(); if (!_wcsicmp(path.extension().c_str(), L".tga")) {
            ensure(data.size() >= 18 && data[1] == 0 && (data[2] == 2 || data[2] == 10) &&
                   (data[16] == 24 || data[16] == 32) && !(data[17] & 0xc0));
            const unsigned cols = data[12] + 256u * data[13], rows = data[14] + 256u * data[15], st = data[16] / 8;
            w = cols, h = rows, budget.fit(w, h), pixels.resize(w * h * 4);
            size_t pos = 18 + data[0];
            for (unsigned idx = 0; idx < cols * rows;) {
                ensure(pos < data.size());
                const unsigned pkt = data[2] == 10 ? data[pos++] : 0, n = (pkt & 127) + 1;
                ensure(n <= cols * rows - idx && pos + st * ((pkt & 128) ? 1 : n) <= data.size());
                for (unsigned j = 0; j < n; ++j, ++idx) {
                    const unsigned x = (data[17] & 16) ? cols - 1 - idx % cols : idx % cols,
                                   y = (data[17] & 32) ? idx / cols : rows - 1 - idx / cols;
                    const auto* s = data.data() + pos;
                    auto* d = pixels.data() + 4 * ((y * h / rows) * w + x * w / cols);
                    d[0] = s[2], d[1] = s[1], d[2] = s[0], d[3] = st == 4 ? s[3] : 255, pos += (pkt & 128) ? 0 : st;
                }
                pos += (pkt & 128) ? st : 0;
            }
            return;
        } ComPtr<IWICBitmapSource>
            orig;
        ComPtr<IWICBitmapScaler> scaler; ComPtr<IWICFormatConverter> conv;
        if (gd::webp::has_riff_magic(data)) { orig = gd::webp::decode_first_frame(wic, data, true, w, h); } else {
            ComPtr<IWICStream> stream;
            ComPtr<IWICBitmapDecoder> dec;
            ComPtr<IWICBitmapFrameDecode> frame;
            check_hresult(wic->CreateStream(&stream));
            check_hresult(stream->InitializeFromMemory(data.data(), DWORD(data.size())));
            check_hresult(wic->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &dec));
            check_hresult(dec->GetFrame(0, &frame));
            check_hresult(frame->GetSize(&w, &h));
            orig = frame;
        } budget.fit(w, h);
        pixels.resize(w * h * 4); check_hresult(wic->CreateBitmapScaler(&scaler));
        check_hresult(scaler->Initialize(orig.Get(), w, h, WICBitmapInterpolationModeLinear));
        check_hresult(wic->CreateFormatConverter(&conv));
        check_hresult(conv->Initialize(scaler.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0,
                                       WICBitmapPaletteTypeCustom));
        check_hresult(conv->CopyPixels(nullptr, w * 4, UINT(pixels.size()), pixels.data())))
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

struct Canvas {
    std::vector<Color> color = std::vector<Color>(width * height);
    std::vector<float> depth, mask;
    size_t work = 160000000;
    FN(
        void triangle(Point a, Point b, Point c, const Texture* tex, Color tint, DrawOptions opt),
        for (const auto& p : {a, b, c})
            ensure(std::abs(p.x) < 1e6f && std::abs(p.y) < 1e6f && std::abs(p.u) < 1e8f && std::abs(p.v) < 1e8f);
        const float bx = b.x - a.x, by = b.y - a.y, cx = c.x - a.x, cy = c.y - a.y, det = bx * cy - by * cx;
        const int x0 = std::max(0, int(std::min({a.x, b.x, c.x}))),
        x1 = std::min(width, int(std::max({a.x, b.x, c.x})) + 1), y0 = std::max(0, int(std::min({a.y, b.y, c.y}))),
        y1 = std::min(height, int(std::max({a.y, b.y, c.y})) + 1);
        if ((opt.cullCCW && det < 0) || std::abs(det) < 1e-6f || x1 <= x0 || y1 <= y0) return;
        const unsigned area = unsigned(x1 - x0) * unsigned(y1 - y0); ensure(work >= area); work -= area;
        const float inv_det = 1.f / det, inv255 = 1.f / 255.f, dj_dx = cy * inv_det, dj_dy = -cx * inv_det,
        dk_dx = -by * inv_det, dk_dy = bx * inv_det, dx0 = x0 + .5f - a.x, dy0 = y0 + .5f - a.y;
        float j_row = dx0 * dj_dx + dy0 * dj_dy, k_row = dx0 * dk_dx + dy0 * dk_dy; const bool has_z = !depth.empty();
        for (int y = y0; y < y1; ++y, j_row += dj_dy, k_row += dk_dy) {
            float j = j_row, k = k_row;
            for (int x = x0, n = y * width + x0; x < x1; ++x, ++n, j += dj_dx, k += dk_dx) {
                const float i = 1.f - j - k, z = a.z * i + b.z * j + c.z * k;
                if (i < 0.f || j < 0.f || k < 0.f || (has_z && z > depth[n]))
                    continue;
                auto src = tint;
                if (tex) {
                    const float u = a.u * i + b.u * j + c.u * k, v = a.v * i + b.v * j + c.v * k;
                    const auto ix = std::min(unsigned((u - std::floor(u)) * tex->w), tex->w - 1),
                               iy = std::min(unsigned((v - std::floor(v)) * tex->h), tex->h - 1);
                    const auto* p = &tex->pixels[4 * (iy * tex->w + ix)];
                    src.r *= p[0] * inv255, src.g *= p[1] * inv255, src.b *= p[2] * inv255, src.a *= p[3] * inv255;
                }
                if (opt.drawMask) {
                    mask[n] += src.a * (1.f - mask[n]);
                    continue;
                }
                src.a *= opt.clipped ? ((opt.flags & csmIsInvertedMask) ? 1.f - mask[n] : mask[n]) : 1.f;
                if (has_z && (src.a <= 32.f * inv255 || ((depth[n] = z), false)))
                    continue;
                auto& dst = color[n];
                const float f = 1.f - src.a;
                (opt.flags & csmBlendAdditive)
                    ? (void)(dst.r = std::min(1.f, dst.r + src.r * src.a), dst.g = std::min(1.f, dst.g + src.g * src.a),
                             dst.b = std::min(1.f, dst.b + src.b * src.a))
                : (opt.flags & csmBlendMultiplicative)
                    ? (void)(dst.r *= f + src.r * src.a, dst.g *= f + src.g * src.a, dst.b *= f + src.b * src.a)
                    : (void)(dst.r = src.r * src.a + dst.r * f, dst.g = src.g * src.a + dst.g * f,
                             dst.b = src.b * src.a + dst.b * f, dst.a += src.a * (1.f - dst.a));
            }
        })
    FN(
        std::wstring png(IWICImagingFactory* wic) const, Bytes rgba(width * height * 4); auto* p = rgba.data();
        bool vis = false; for (auto c : color) {
            const float f = c.a > 0 ? 255.f / c.a : 0;
            for (float ch : {c.b, c.g, c.r})
                *p++ = uint8_t(std::clamp(ch * f + .5f, 0.f, 255.f));
            *p++ = uint8_t(c.a * 255 + .5f), vis |= c.a > .01f;
        } ensure(vis);
        ComPtr<IStream> stream; ComPtr<IWICBitmapEncoder> enc; ComPtr<IWICBitmapFrameEncode> frame;
        auto fmt = GUID_WICPixelFormat32bppBGRA; STATSTG st{};
        check_hresult(CreateStreamOnHGlobal(nullptr, TRUE, &stream));
        check_hresult(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc));
        check_hresult(enc->Initialize(stream.Get(), WICBitmapEncoderNoCache));
        check_hresult(enc->CreateNewFrame(&frame, nullptr)); check_hresult(frame->Initialize(nullptr));
        check_hresult(frame->SetSize(width, height)); check_hresult(frame->SetPixelFormat(&fmt));
        ensure(fmt == GUID_WICPixelFormat32bppBGRA);
        check_hresult(frame->WritePixels(height, width * 4, UINT(rgba.size()), rgba.data()));
        check_hresult(frame->Commit()); check_hresult(enc->Commit()); check_hresult(stream->Stat(&st, STATFLAG_NONAME));
        ensure(st.cbSize.QuadPart > 0 && st.cbSize.QuadPart < 4 << 20); Bytes bytes(st.cbSize.LowPart); ULONG got = 0;
        check_hresult(stream->Seek({}, STREAM_SEEK_SET, nullptr));
        check_hresult(stream->Read(bytes.data(), ULONG(bytes.size()), &got)); ensure(got == bytes.size());
        DWORD cnt = 0; constexpr DWORD b64 = CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF;
        ensure(CryptBinaryToStringW(bytes.data(), got, b64, nullptr, &cnt) != 0); std::wstring out(cnt, 0);
        ensure(CryptBinaryToStringW(bytes.data(), got, b64, out.data(), &cnt) != 0); out.resize(cnt); return out)
};

FN(
    void render_pmx(Canvas& cv, IWICImagingFactory* wic, const fs::path& path, Camera cam),
    auto mesh = parse_pmx(gd::characters::read_file(path, 128 << 20), path.parent_path());
    PmxFrame f(mesh.half_width, mesh.half_height, 2 * cam.zoom * (1920.f / 1080), 2 * cam.zoom, cam.x / 540 - 1,
               1 - cam.y / 960);
    cv.depth.assign(width * height, 2.f); std::vector<Texture> textures(mesh.textures.size()); size_t rem = 128 << 20;
    TextureBudget budget;
    auto pt =
        [&](unsigned idx) {
            const auto& v = mesh.vertices[mesh.indices[idx]];
            return Point{(1 + v.x * f.sx + f.x) * width / 2, (1 - v.y * f.sy - f.y) * height / 2, v.z, v.u, v.v};
        };
    unsigned off = 0; for (const auto& part : mesh.materials) {
        const auto& c = part.color;
        if (part.count && c[3] > 0) {
            auto* tex = part.texture >= 0 ? &textures[part.texture] : nullptr;
            WHEN(tex && tex->pixels.empty(), tex->load(wic, mesh.textures[part.texture], budget, rem));
            for (unsigned i = off; i < off + part.count; i += 3)
                cv.triangle(pt(i), pt(i + 1), pt(i + 2), tex, {c[0], c[1], c[2], c[3]},
                            {.cullCCW = !part.double_sided});
        }
        off += part.count;
    })

FN(
    void render_image(Canvas& cv, IWICImagingFactory* wic, const fs::path& path, Camera cam), Texture tex;
    TextureBudget budget; size_t rem = 64 << 20; tex.load(wic, path, budget, rem);
    const float ext = float(std::max(tex.w, tex.h)), hw = float(tex.w) / ext, hh = float(tex.h) / ext,
    uv1 = 1.f - 1e-5f;
    PmxFrame f(hw, hh, 2 * cam.zoom * (1920.f / 1080), 2 * cam.zoom, cam.x / 540 - 1, 1 - cam.y / 960);
    auto pt =
        [&](float vx, float vy, float u, float v) {
            return Point{(1 + vx * f.sx + f.x) * width / 2, (1 - vy * f.sy - f.y) * height / 2, 0, u, v};
        };
    const Point p00 = pt(-hw, hh, 0.f, 0.f), p10 = pt(hw, hh, uv1, 0.f), p01 = pt(-hw, -hh, 0.f, uv1),
    p11 = pt(hw, -hh, uv1, uv1);
    cv.triangle(p00, p10, p01, &tex, {1, 1, 1, 1}, {.cullCCW = false});
    cv.triangle(p01, p10, p11, &tex, {1, 1, 1, 1}, {.cullCCW = false}))

FN(
    void render_live(Canvas& cv, IWICImagingFactory* wic, const fs::path& path, Camera cam, Portrait& res),
    using namespace winrt::Windows::Data::Json;
    auto json = gd::characters::read_file(path, 4 << 20);
    std::string_view text(reinterpret_cast<const char*>(json.data()), json.size());
    WHEN(text.starts_with("\xef\xbb\xbf"), text.remove_prefix(3));
    auto manifest = JsonObject::Parse(winrt::to_hstring(text)); ensure(manifest.GetNamedNumber(L"Version") == 3);
    auto refs = manifest.GetNamedObject(L"FileReferences"); auto files = refs.GetNamedArray(L"Textures");
    ensure(files.Size() > 0 && files.Size() <= 16);
    auto bytes = gd::characters::read_file(asset(path.parent_path(), refs.GetNamedString(L"Moc").c_str()), 64 << 20);
    ensure(bytes.size() >= 1920 && !memcmp(bytes.data(), "MOC3", 4) && bytes[4] >= 1 && bytes[4] <= 5 && !bytes[5]);
    using Aligned = std::unique_ptr<void, decltype(&_aligned_free)>; const unsigned sz = unsigned(bytes.size());
    Aligned data(_aligned_malloc(sz, csmAlignofMoc), _aligned_free); ensure(bool(data));
    memcpy(data.get(), bytes.data(), sz); ensure(csmHasMocConsistency(data.get(), sz) != 0);
    auto* moc = csmReviveMocInPlace(data.get(), sz); ensure(moc != nullptr);
    const unsigned len = csmGetSizeofModel(moc); ensure(len && len <= 128 << 20);
    Aligned storage(_aligned_malloc(len, csmAlignofModel), _aligned_free); ensure(bool(storage));
    auto* model = csmInitializeModelInPlace(moc, storage.get(), len); ensure(model != nullptr); csmUpdateModel(model);
    const int count = csmGetDrawableCount(model); ensure(count > 0 && count <= 65536);
    const auto* vis = csmGetDrawableDynamicFlags(model), *flg = csmGetDrawableConstantFlags(model);
    const auto* opa = csmGetDrawableOpacities(model); const auto* idx = csmGetDrawableIndices(model);
    const auto* szs = csmGetDrawableIndexCounts(model), *cnt = csmGetDrawableVertexCounts(model),
    *maps = csmGetDrawableTextureIndices(model), *ord = csmGetDrawableRenderOrders(model),
    *mcnt = csmGetDrawableMaskCounts(model);
    const auto* vtx = csmGetDrawableVertexPositions(model), *uv = csmGetDrawableVertexUvs(model);
    const auto* msk = csmGetDrawableMasks(model); std::vector<int> ids(count); std::iota(ids.begin(), ids.end(), 0);
    std::stable_sort(ids.begin(), ids.end(), [&](int a, int b) { return ord[a] < ord[b]; }); TextureBudget budget;
    size_t rem = (192 << 20) - sz, tris = 4000000; std::vector<Texture> textures(files.Size());
    for (unsigned i = 0; i < files.Size(); ++i) textures[i].load(
        wic, asset(path.parent_path(), files.GetStringAt(i).c_str()), budget, rem);
    csmVector2 dims{}, origin{}; float ppu = 0; csmReadCanvasInfo(model, &dims, &origin, &ppu);
    ensure(dims.X > 0 && dims.Y > 0 && ppu > 0); float scale = ppu / dims.X; if (manifest.HasKey(L"Layout")) {
        auto lay = manifest.GetNamedObject(L"Layout");
        scale = lay.HasKey(L"Width")    ? float(lay.GetNamedNumber(L"Width")) * ppu / dims.X
                : lay.HasKey(L"Height") ? float(lay.GetNamedNumber(L"Height")) * ppu / dims.Y
                                        : scale;
    } ensure(scale > 0 && std::isfinite(scale));
    const float cx = cam.x / 540 - 1, cy = 1 - cam.y / 960;
    float view[16]{2 * cam.zoom * (1920.f / 1080), 0, 0, 0, 0, 2 * cam.zoom, 0, 0, 0, 0, 1, 0, cx, cy, 0, 1};
    float local[16]{scale, 0, 0, 0, 0, scale, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; Framing framing;
    std::vector<const float*> xy(count); for (int i = 0; i < count; ++i) xy[i] = reinterpret_cast<const float*>(vtx[i]);
    ensure(framing.measure({count, vis, opa, cnt, xy.data()}, local, view)); framing.apply(view);
    res.nativeScale = 1.f / framing.scale; res.nativeX = (cx - view[12] * res.nativeScale) * 50;
    res.nativeY = (view[13] * res.nativeScale - cy) * 50;
    ensure(std::isfinite(res.nativeX) && std::isfinite(res.nativeY) && res.nativeScale < 10000);
    auto draw =
        [&](int id, bool is_mask) {
            ensure(id >= 0 && id < count && szs[id] >= 0 && szs[id] % 3 == 0 && size_t(szs[id] / 3) <= tris);
            if (tris -= szs[id] / 3; !szs[id])
                return;
            ensure(unsigned(maps[id]) < textures.size() && std::isfinite(opa[id]));
            auto pt = [&](int j) {
                const auto k = idx[id][j];
                ensure(k < cnt[id]);
                return Point{(1 + view[12] + vtx[id][k].X * scale * view[0]) * width / 2,
                             (1 - view[13] - vtx[id][k].Y * scale * view[5]) * height / 2, 0, uv[id][k].X,
                             1 - uv[id][k].Y};
            };
            for (int j = 0; j < szs[id]; j += 3)
                cv.triangle(pt(j), pt(j + 1), pt(j + 2), &textures[maps[id]],
                            {1, 1, 1, is_mask ? 1.f : std::clamp(opa[id], 0.f, 1.f)},
                            {.flags = flg[id], .drawMask = is_mask, .clipped = mcnt[id] > 0});
        };
    int last = -1; for (int i : ids) if ((vis[i] & csmIsVisible) && opa[i] > 0) {
        const int n = mcnt[i];
        ensure(n >= 0 && n <= count);
        if (n && (last < 0 || mcnt[last] != n || !std::equal(msk[i], msk[i] + n, msk[last]))) {
            ensure(cv.work >= width * height / 8), cv.work -= width * height / 8, cv.mask.assign(width * height, 0);
            for (int j = 0; j < n; ++j)
                draw(msk[i][j], true);
            last = i;
        }
        draw(i, false);
    })
} // namespace preview

FN(Portrait character_preview(const Path& path, unsigned slot), preview::ensure(slot < std::size(preview::cameras));
   winrt::init_apartment(); Defer apt{[] { winrt::uninit_apartment(); }}; ComPtr<IWICImagingFactory> wic;
   winrt::check_hresult(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)));
   preview::Canvas cv; Portrait res; const auto k = gd::characters::kind(path.native());
   if (k == gd::characters::Kind::Pmx) preview::render_pmx(cv, wic.Get(), path, preview::cameras[slot]);
   else if (k == gd::characters::Kind::Live2D) preview::render_live(cv, wic.Get(), path, preview::cameras[slot], res);
   else if (k == gd::characters::Kind::Image) preview::render_image(cv, wic.Get(), path, preview::cameras[slot]);
   else throw std::runtime_error("Unsupported model type"); res.png = cv.png(wic.Get()); return res)

FN(std::wstring video_hint(const std::wstring& file), std::error_code ec;
   if (gd::backgrounds::kind(file) != gd::backgrounds::Kind::Video || !std::filesystem::is_regular_file(file, ec) ||
       FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return {};
   Defer co{[] { CoUninitialize(); }}; if (FAILED(MFStartup(MF_VERSION, MFSTARTUP_LITE))) return {};
   Defer mf{[] { MFShutdown(); }}; ComPtr<IMFSourceReader> rdr; ComPtr<IMFMediaType> type; GUID codec{};
   if (FAILED(MFCreateSourceReaderFromURL(file.c_str(), nullptr, &rdr)) ||
       FAILED(rdr->GetNativeMediaType(DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0, &type)) ||
       FAILED(type->GetGUID(MF_MT_SUBTYPE, &codec))) return {};
   const auto p = MFGetAttributeUINT32(type.Get(), MF_MT_MPEG2_PROFILE, 0);
   return (codec == MFVideoFormat_H264 || codec == MFVideoFormat_H264_ES)
              ? (p == eAVEncH264VProfile_High10 ? L"H.264 High 10"
                 : p == eAVEncH264VProfile_422  ? L"H.264 High 4:2:2"
                 : p == eAVEncH264VProfile_444  ? L"H.264 High 4:4:4"
                                                : L"")
              : (codec == MFVideoFormat_AV1 ? L"AV1" : L""))

template <typename Parse>
FN(
    bool read_log(const Path& path, bool include_hdr, Parse parse),
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    const std::streamoff size = in.tellg(); if (size < 0) return false;
    auto range =
        [&](std::streamoff start, std::streamoff len, bool complete_end, bool partial_start) {
            std::string bytes(size_t(len), '\0');
            in.clear(), in.seekg(start), in.read(bytes.data(), len), bytes.resize(size_t(in.gcount()));
            size_t pos = partial_start ? bytes.find('\n') : 0;
            if (partial_start && pos++ == bytes.npos)
                return;
            for (size_t end = 0; pos < bytes.size(); pos = end + 1) {
                end = bytes.find('\n', pos);
                if (end == bytes.npos && !complete_end)
                    break;
                WHEN(std::min(end, bytes.size()) - pos < 16384,
                     parse(bytes.substr(pos, end == bytes.npos ? end : end - pos)));
                if (end == bytes.npos)
                    break;
            }
        };
    constexpr std::streamoff head = 512 * 1024, tail = 4 * 1024 * 1024; std::streamoff start = 0;
    if (include_hdr && size > head + tail) {
        constexpr std::string_view mk = "I:launcher: SpiceTools Bootstrap";
        for (std::streamoff end = size; end > 0;) {
            const auto off = std::max<std::streamoff>(0, end - head);
            std::string blk(size_t(std::min<std::streamoff>(size - off, end - off + mk.size())), '\0');
            in.clear(), in.seekg(off), in.read(blk.data(), std::streamsize(blk.size()));
            if (const auto p = blk.rfind(mk); p != blk.npos) {
                start = std::max<std::streamoff>(0, off + std::streamoff(p) - 128);
                break;
            }
            end = off;
        }
    } size - start <=
            head + tail
        ? range(start, size - start, true, start != 0)
        : (WHEN(include_hdr, range(start, head, false, start != 0)), range(size - tail, tail, true, true));
    return true)

FN(std::time_t modified(const Path& path), WIN32_FILE_ATTRIBUTE_DATA a{};
   if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a) ||
       (a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) return 0;
   ULARGE_INTEGER ticks{{a.ftLastWriteTime.dwLowDateTime, a.ftLastWriteTime.dwHighDateTime}};
   return ticks.QuadPart >= 116444736000000000ULL
              ? std::time_t((ticks.QuadPart - 116444736000000000ULL) / 10000000)
              : 0) FN(std::wstring fmt_date(std::time_t t), std::tm loc{}; wchar_t buf[32]{};
                      WHEN(t && localtime_s(&loc, &t) == 0,
                           std::wcsftime(buf, std::size(buf), L"%Y-%m-%d %H:%M:%S", &loc));
                      return buf)

    FN(
        void parse_plugin_line(DiagnosticFacts& run, const std::string& s), const auto cfg = s.find("Config file:");
        WHEN(cfg != s.npos || s.find("Plugin disabled:") != s.npos || s.find("DISABLED:") != s.npos ||
                 s.find("ERROR: output routing configuration rejected") != s.npos,
             (run.clear(), WHEN(cfg == s.npos, run[L"stopped"] = L"1")));
        unsigned hz = 0, dev = 0, w = 0, h = 0, ready = 0, total = 0;
        const auto r = s.find("; requested output "), ex = s.find("Exclusive output: "),
        smp = s.find("Present callbacks ");
        WHEN(r != s.npos && sscanf_s(s.c_str() + r, "; requested output %*ux%*u @ %u Hz", &hz) == 1,
             run[L"requested"] = std::to_wstring(hz));
        WHEN(ex != s.npos &&
                 sscanf_s(s.c_str() + ex, "Exclusive output: \\\\.\\DISPLAY%u adapter=%*u %ux%u @ %u Hz Windowed=0",
                          &dev, &w, &h, &hz) == 4 &&
                 s.find("Windowed=0", ex) != s.npos,
             run[L"exclusive." + std::to_wstring(dev)] = std::to_wstring(w) + L"×" + std::to_wstring(h) + L" @ " +
                                                         std::to_wstring(hz) + L" Hz");
        double cad = 0;
        if (smp != s.npos &&
            sscanf_s(s.c_str() + smp, "Present callbacks %lf Hz; output ready %u/%u", &cad, &ready, &total) == 3 &&
            std::isfinite(cad) && cad >= 0 && cad < 10000 && total && ready <= total) {
            wchar_t rate[24];
            swprintf_s(rate, L"%.2f", cad);
            run[L"callback"] = rate, run[L"ready"] = std::to_wstring(ready), run[L"frames"] = std::to_wstring(total);
        })

        FN(
            void probe_nvidia(DiagnosticFacts& facts), if (NvAPI_Initialize() != NVAPI_OK) return;
            Defer drv{[] { NvAPI_Unload(); }}; NvDRSSessionHandle sess = nullptr;
            if (NvAPI_DRS_CreateSession(&sess) != NVAPI_OK) return;
            Defer guard{[&] { NvAPI_DRS_DestroySession(sess); }}; if (NvAPI_DRS_LoadSettings(sess) != NVAPI_OK) return;
            NvDRSProfileHandle prof = nullptr; NVDRS_APPLICATION app{}; app.version = NVDRS_APPLICATION_VER;
            NvAPI_UnicodeString exe{}; constexpr wchar_t launcher[] = L"spice64.exe";
            std::copy_n(launcher, std::size(launcher), exe);
            const auto found = NvAPI_DRS_FindApplicationByName(sess, exe, &prof, &app);
            if (found == NVAPI_EXECUTABLE_NOT_FOUND && NvAPI_DRS_GetCurrentGlobalProfile(sess, &prof) == NVAPI_OK)
                facts[L"nvScope"] = L"global";
            else if (found == NVAPI_OK) facts[L"nvScope"] = L"spice64.exe"; else return; NVDRS_SETTING st{};
            st.version = NVDRS_SETTING_VER;
            WHEN(NvAPI_DRS_GetSetting(sess, prof, FRL_FPS_ID, &st) == NVAPI_OK && st.settingType == NVDRS_DWORD_TYPE,
                 facts[L"cap"] = std::to_wstring(st.u32CurrentValue));
            if (NvAPI_DRS_GetSetting(sess, prof, VSYNCMODE_ID, &st) == NVAPI_OK && st.settingType == NVDRS_DWORD_TYPE) {
                static constexpr DWORD ids[]{VSYNCMODE_PASSIVE,       VSYNCMODE_FORCEON,       VSYNCMODE_FORCEOFF,
                                             VSYNCMODE_FLIPINTERVAL2, VSYNCMODE_FLIPINTERVAL3, VSYNCMODE_FLIPINTERVAL4,
                                             VSYNCMODE_VIRTUAL};
                static constexpr const wchar_t* nms[]{L"app", L"on", L"off", L"1/2", L"1/3", L"1/4", L"fast"};
                for (size_t i = 0; i < std::size(ids); ++i)
                    WHEN(st.u32CurrentValue == ids[i], facts[L"vsync"] = nms[i]);
            })

            FN(
                DiagnosticFacts diagnose(const Path& ini, const Path& selected_spice_log), DiagnosticFacts facts,
                launch, run, mirrored;
                const auto dir = ini.parent_path(); Path spice = selected_spice_log; if (spice.empty()) {
                    std::time_t newest = 0;
                    for (const auto& p : {dir, lower(dir.filename().wstring()) == L"modules" ? dir.parent_path() : dir})
                        for (auto n : {L"log.txt", L"spice2x.log", L"spice.log"})
                            if (const auto st = modified(p / n); st > newest)
                                newest = st, spice = p / n;
                } SpiceLaunchOptions opts;
                std::time_t launch_time = 0;
                if (read_log(spice, true,
                             [&](const std::string& s) {
                                 if (s.find(":launcher: SpiceTools Bootstrap") != s.npos) {
                                     launch.clear(), opts = {}, mirrored.clear(), launch_time = 0;
                                     std::tm tm{};
                                     WHEN(sscanf_s(s.c_str(), "[%d/%d/%d %d:%d:%d]", &tm.tm_year, &tm.tm_mon,
                                                   &tm.tm_mday, &tm.tm_hour, &tm.tm_min, &tm.tm_sec) == 6,
                                          (tm.tm_year -= 1900, --tm.tm_mon, tm.tm_isdst = -1,
                                           launch_time = std::mktime(&tm)));
                                 }
                                 WHEN(s.find(":debughook:") != s.npos, parse_plugin_line(mirrored, s));
                                 opts.read(s, launch);
                                 WHEN(s.find(":nvapi: disabling max framerate") != s.npos,
                                      launch[L"driverRequest"] = L"1");
                                 if (const auto lay = s.find("arena model: "); lay != s.npos)
                                     for (auto mode : {"four-window", "single-window", "two-window", "three-window"})
                                         WHEN(!s.compare(lay + 13, strlen(mode), mode),
                                              launch[L"layout"] = std::wstring(mode, mode + strlen(mode)));
                                 WHEN(s.find("loading hook DLL") != s.npos && s.find("gd-arena-fix.dll") != s.npos,
                                      launch[L"loaded"] = L"1");
                                 unsigned rate = 0;
                                 const auto ov = s.find("force refresh rate:");
                                 WHEN(ov != s.npos &&
                                          sscanf_s(s.c_str() + ov, "force refresh rate: %*u => %u", &rate) == 1,
                                      launch[L"forced"] = std::to_wstring(rate));
                                 const auto d3d = s.find("D3D9Ex fullscreen display mode for adapter 0:"),
                                            hz = s.find("RefreshRate:", d3d);
                                 WHEN(hz != s.npos && sscanf_s(s.c_str() + hz, "RefreshRate: %u", &rate) == 1 && rate,
                                      launch[L"spiceMode"] = std::to_wstring(rate));
                             })) facts[L"spiceFile"] = spice.wstring(),
                facts[L"spiceDate"] = fmt_date(modified(spice)), facts.insert(launch.begin(), launch.end());
                const Path plugin = dir / L"gd-arena-fix.log"; const auto stamp = modified(plugin);
                if (read_log(plugin, false, [&](const std::string& line) { parse_plugin_line(run, line); })) {
                    facts[L"pluginFile"] = plugin.wstring(), facts[L"pluginDate"] = fmt_date(stamp);
                    WHEN(launch_time > 0 && stamp && stamp + 2 < launch_time, (facts[L"olderRun"] = L"1", run.clear()));
                } WHEN(!run.contains(L"callback") && !run.contains(L"stopped") &&
                           (mirrored.contains(L"callback") || mirrored.contains(L"stopped")),
                       (run = std::move(mirrored), facts[L"fromSpice"] = L"1"));
                facts.insert(run.begin(), run.end()); probe_nvidia(facts); const auto inv = monitors();
                std::wstring desktops; std::map<std::wstring, DWORD> desktop_rates; for (const auto& mon : inv) {
                    DEVMODEW dm{};
                    dm.dmSize = sizeof(dm);
                    WHEN(EnumDisplaySettingsW(mon.device.c_str(), ENUM_CURRENT_SETTINGS, &dm) &&
                             dm.dmDisplayFrequency > 1,
                         (desktop_rates.emplace(mon.device, dm.dmDisplayFrequency),
                          desktops += (desktops.empty() ? L"" : L"\n") + mon.device + L" · " +
                                      std::to_wstring(dm.dmPelsWidth) + L"×" + std::to_wstring(dm.dmPelsHeight) +
                                      L" @ " + std::to_wstring(dm.dmDisplayFrequency) + L" Hz"));
                } WHEN(!desktops.empty(), facts[L"desktops"] = desktops);
                Model m; try { m = Model::open(ini); } catch (const std::exception&) {
                    return facts;
                } if (!m.loaded.exists) return facts;
                facts[L"enabled"] = m.get(L"outputs.enabled"); facts[L"target"] = m.get(L"display.refresh");
                facts[L"customRouting"] = m.get(L"outputs.customrouting");
                if (!m.on(L"outputs.enabled") || !m.on(L"outputs.customrouting")) return facts;
                for (std::wstring role : {L"main", L"touch", L"left", L"right"}) {
                    const auto pfx = L"output." + role + L".", rep = L"route." + role + L".";
                    if (!m.on(pfx + L"enabled"))
                        continue;
                    const auto dst = m.get(pfx + L"monitor");
                    facts[rep + L"device"] = dst, facts[rep + L"mode"] = lower(m.get(pfx + L"mode")),
                                facts[rep + L"hz"] = m.get(pfx + L"refresh");
                    auto mon = match_monitor(inv, dst);
                    WHEN(!mon && lower(m.get(L"outputs.missingmonitor")) == L"primary" &&
                             (mon = match_monitor(inv, L"primary")),
                         facts[rep + L"fallback"] = dst);
                    if (mon) {
                        facts[rep + L"connected"] = L"1", facts[rep + L"device"] = mon->device;
                        const auto it = desktop_rates.find(mon->device);
                        WHEN(it != desktop_rates.end(), facts[rep + L"desktop"] = std::to_wstring(it->second));
                    }
                } return facts)

                constexpr wchar_t origin[] = L"https://studio.invalid";
const std::wstring page = std::wstring(origin) + L"/index.html";
struct Asset {
    const wchar_t* path;
    int id;
    const wchar_t* mime;
};
const Asset assets[] = {
#include "studio_assets.inc"
};
HWND window;
ComPtr<ICoreWebView2Controller> controller;
ComPtr<ICoreWebView2> webview;
Model model;
bool dirty = false;
std::wstring pending_save, language, rendering, video_field, video_path;
constexpr UINT_PTR save_timer = 5, video_timer = 6;
std::vector<HWND> labels;
std::future<DiagnosticFacts> report;
std::future<Portrait> portrait;
struct PreviewRequest {
    std::wstring id, path;
    unsigned slot;
};
std::optional<PreviewRequest> pending;
std::map<std::wstring, Path> preview_media;
std::map<std::wstring, std::wstring> video_requests;
std::future<std::wstring> video_result;
Path selected_log;
HANDLE game = nullptr;
std::optional<DisplayCheck> pending_check;

FN(void cancel_autosave(), KillTimer(window, save_timer); pending_save.clear())
bool is_preview_field(std::wstring_view field) {
    return field.starts_with(L"backgrounds.") || field.starts_with(L"shutters.") || field.starts_with(L"notes.");
}
const wchar_t* preview_media_kind(std::wstring_view field, const std::wstring& path) {
    if (path.empty())
        return nullptr;
    std::error_code ec;
    const Path p(path);
    if (field.starts_with(L"notes.")) {
        return gd::notes::kind(path) == gd::notes::Kind::Image && std::filesystem::is_regular_file(p, ec) ? L"image"
                                                                                                          : nullptr;
    }
    if (field.starts_with(L"backgrounds.") || field.starts_with(L"shutters.")) {
        const auto k = gd::backgrounds::kind(path);
        if ((k != gd::backgrounds::Kind::Image && k != gd::backgrounds::Kind::Video) ||
            !std::filesystem::is_regular_file(p, ec))
            return nullptr;
        return k == gd::backgrounds::Kind::Video ? L"video" : L"image";
    }
    return nullptr;
}
void sync_preview_media_from_model() {
    preview_media.clear();
    for (const auto& [k, f] : model.all_fields()) {
        if (!is_preview_field(k))
            continue;
        const auto val = f.value();
        if (preview_media_kind(k, val))
            preview_media.emplace(k, Path(val));
    }
}
const wchar_t* preview_mime(const Path& path) {
    const auto ext = lower(path.extension().wstring());
    if (ext == L".png")
        return L"image/png";
    if (ext == L".jpg" || ext == L".jpeg")
        return L"image/jpeg";
    if (ext == L".webp")
        return L"image/webp";
    if (ext == L".gif")
        return L"image/gif";
    if (ext == L".bmp")
        return L"image/bmp";
    if (ext == L".tif" || ext == L".tiff")
        return L"image/tiff";
    if (ext == L".mp4" || ext == L".m4v")
        return L"video/mp4";
    if (ext == L".webm")
        return L"video/webm";
    if (ext == L".mov")
        return L"video/quicktime";
    if (ext == L".mkv")
        return L"video/x-matroska";
    if (ext == L".avi")
        return L"video/x-msvideo";
    if (ext == L".wmv")
        return L"video/x-ms-wmv";
    return nullptr;
}
bool parse_u64(std::wstring_view s, uint64_t& out) {
    if (s.empty())
        return false;
    uint64_t v = 0;
    for (wchar_t c : s) {
        if (c < L'0' || c > L'9')
            return false;
        const uint64_t d = uint64_t(c - L'0');
        if (v > (UINT64_MAX - d) / 10)
            return false;
        v = v * 10 + d;
    }
    out = v;
    return true;
}
bool parse_byte_range(std::wstring_view hdr, uint64_t file_size, uint64_t& start, uint64_t& end) {
    while (!hdr.empty() && (hdr.front() == L' ' || hdr.front() == L'\t'))
        hdr.remove_prefix(1);
    while (!hdr.empty() && (hdr.back() == L' ' || hdr.back() == L'\t'))
        hdr.remove_suffix(1);
    if (hdr.size() < 6 || _wcsnicmp(hdr.data(), L"bytes=", 6) != 0)
        return false;
    hdr.remove_prefix(6);
    const auto dash = hdr.find(L'-');
    if (dash == hdr.npos || file_size == 0)
        return false;
    const auto s_part = hdr.substr(0, dash), e_part = hdr.substr(dash + 1);
    if (!parse_u64(s_part, start) || start >= file_size)
        return false;
    if (e_part.empty()) {
        end = file_size - 1;
        return true;
    }
    if (!parse_u64(e_part, end) || end < start)
        return false;
    end = std::min<uint64_t>(end, file_size - 1);
    return true;
}
struct TaskString {
    LPWSTR p = nullptr;
    FN(~TaskString(), CoTaskMemFree(p))
};
HRESULT serve_preview_media(ICoreWebView2Environment* env, ICoreWebView2WebResourceRequest* req, std::wstring_view rel,
                            ComPtr<ICoreWebView2WebResourceResponse>& resp) {
    if (const auto q = rel.find_first_of(L"?#"); q != rel.npos)
        rel = rel.substr(0, q);
    const auto it = preview_media.find(std::wstring(rel));
    const wchar_t* mime = it != preview_media.end() ? preview_mime(it->second) : nullptr;
    if (!mime) {
        return env->CreateWebResourceResponse(nullptr, 404, L"Not found",
                                              L"Cache-Control: no-store\r\nX-Content-Type-Options: nosniff", &resp);
    }
    HANDLE h = CreateFileW(it->second.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        return env->CreateWebResourceResponse(nullptr, 404, L"Not found",
                                              L"Cache-Control: no-store\r\nX-Content-Type-Options: nosniff", &resp);
    }
    Defer close_h{[&] {
        if (h != INVALID_HANDLE_VALUE)
            CloseHandle(h);
    }};
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart < 0) {
        return env->CreateWebResourceResponse(nullptr, 404, L"Not found",
                                              L"Cache-Control: no-store\r\nX-Content-Type-Options: nosniff", &resp);
    }
    const uint64_t file_size = uint64_t(sz.QuadPart);
    ComPtr<ICoreWebView2HttpRequestHeaders> req_hdrs;
    TaskString range_hdr;
    const bool has_range = req && SUCCEEDED(req->get_Headers(&req_hdrs)) && req_hdrs &&
                           SUCCEEDED(req_hdrs->GetHeader(L"Range", &range_hdr.p)) && range_hdr.p && *range_hdr.p;
    if (has_range) {
        uint64_t start = 0, end = 0;
        if (!parse_byte_range(range_hdr.p, file_size, start, end)) {
            const std::wstring h416 = L"Content-Range: bytes */" + std::to_wstring(file_size) +
                                      L"\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff";
            return env->CreateWebResourceResponse(nullptr, 416, L"Range Not Satisfiable", h416.c_str(), &resp);
        }
        constexpr uint64_t max_chunk = 2ULL * 1024 * 1024;
        end = std::min<uint64_t>(end, start + max_chunk - 1);
        const size_t chunk_len = size_t(end - start + 1);
        LARGE_INTEGER pos{};
        pos.QuadPart = LONGLONG(start);
        if (!SetFilePointerEx(h, pos, nullptr, FILE_BEGIN)) {
            return env->CreateWebResourceResponse(nullptr, 404, L"Not found",
                                                  L"Cache-Control: no-store\r\nX-Content-Type-Options: nosniff", &resp);
        }
        std::vector<BYTE> buf(chunk_len);
        size_t total = 0;
        while (total < chunk_len) {
            DWORD got = 0;
            if (!ReadFile(h, buf.data() + total, DWORD(chunk_len - total), &got, nullptr) || got == 0)
                break;
            total += got;
        }
        if (total == 0) {
            return env->CreateWebResourceResponse(nullptr, 404, L"Not found",
                                                  L"Cache-Control: no-store\r\nX-Content-Type-Options: nosniff", &resp);
        }
        end = start + total - 1;
        ComPtr<IStream> strm;
        strm.Attach(SHCreateMemStream(buf.data(), UINT(total)));
        if (!strm)
            return E_OUTOFMEMORY;
        const std::wstring h206 = L"Content-Type: " + std::wstring(mime) +
                                  L"\r\nAccept-Ranges: bytes\r\nContent-Range: bytes " + std::to_wstring(start) + L"-" +
                                  std::to_wstring(end) + L"/" + std::to_wstring(file_size) + L"\r\nContent-Length: " +
                                  std::to_wstring(total) +
                                  L"\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff";
        return env->CreateWebResourceResponse(strm.Get(), 206, L"Partial Content", h206.c_str(), &resp);
    }
    ComPtr<IStream> strm;
    constexpr uint64_t mem_limit = 32ULL * 1024 * 1024;
    if (file_size <= mem_limit) {
        std::vector<BYTE> buf(static_cast<size_t>(file_size));
        size_t total = 0;
        while (total < buf.size()) {
            DWORD got = 0;
            if (!ReadFile(h, buf.data() + total, DWORD(buf.size() - total), &got, nullptr) || got == 0)
                break;
            total += got;
        }
        if (total != buf.size()) {
            return env->CreateWebResourceResponse(nullptr, 404, L"Not found",
                                                  L"Cache-Control: no-store\r\nX-Content-Type-Options: nosniff", &resp);
        }
        strm.Attach(SHCreateMemStream(buf.empty() ? nullptr : buf.data(), UINT(buf.size())));
    } else {
        CloseHandle(h);
        h = INVALID_HANDLE_VALUE;
        if (FAILED(SHCreateStreamOnFileEx(it->second.c_str(), STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL,
                                          FALSE, nullptr, &strm)))
            strm.Reset();
    }
    if (!strm) {
        return env->CreateWebResourceResponse(nullptr, 404, L"Not found",
                                              L"Cache-Control: no-store\r\nX-Content-Type-Options: nosniff", &resp);
    }
    const std::wstring h200 = L"Content-Type: " + std::wstring(mime) + L"\r\nAccept-Ranges: bytes\r\nContent-Length: " +
                              std::to_wstring(file_size) +
                              L"\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff";
    return env->CreateWebResourceResponse(strm.Get(), 200, L"OK", h200.c_str(), &resp);
}
FN(void start_preview(), if (!pending || portrait.valid()) return; rendering = pending->id;
   portrait = std::async(std::launch::async, character_preview, Path(pending->path), pending->slot); pending.reset();
   SetTimer(window, 4, 30, nullptr))
FN(void start_video_check(), if (video_result.valid() || video_requests.empty()) return;
   auto next = video_requests.begin(); video_field = next->first; video_path = std::move(next->second);
   video_requests.erase(next); video_result = std::async(std::launch::async, video_hint, video_path);
   SetTimer(window, video_timer, 80, nullptr))
FN(std::wstring tr(const wchar_t* en, const wchar_t* cn, const wchar_t* tw), return language == L"zh-CN"   ? cn
                                                                                    : language == L"zh-TW" ? tw
                                                                                                           : en)
FN(
    std::wstring quote(const std::wstring& s), std::wstring out = L"\""; for (wchar_t c : s) {
        WHEN(c == L'"' || c == L'\\', out += L'\\');
        wchar_t buf[8];
        c < 32 ? (swprintf_s(buf, L"\\u%04x", unsigned(c)), out += buf) : (out += c);
    } return out + L"\"")
FN(const wchar_t* jb(bool b), return b ? L"true" : L"false")
FN(void check_wv(HRESULT hr), if (FAILED(hr)) throw std::runtime_error("WebView2 initialization failed."))
FN(void post(const std::wstring& json), webview->PostWebMessageAsJson(json.c_str()))

FN(
    Path latest_profile(), const auto dir = model.path.parent_path(); WIN32_FIND_DATAW f{};
    const auto search = FindFirstFileW((dir / L"gd-arena-fix.profile-*-*.csv").c_str(), &f);
    if (search == INVALID_HANDLE_VALUE) return {}; Defer guard{[&] { FindClose(search); }}; Path latest; FILETIME mod{};
    do {
        std::wstring_view n(f.cFileName);
        if ((f.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) || f.nFileSizeHigh ||
            f.nFileSizeLow < 64 || CompareFileTime(&f.ftLastWriteTime, &mod) <= 0 ||
            !n.starts_with(L"gd-arena-fix.profile-") || !n.ends_with(L".csv"))
            continue;
        n.remove_prefix(21), n.remove_suffix(4);
        const auto sp = n.find_first_not_of(L"0123456789");
        if (!sp || sp == n.npos || n[sp] != L'-' || sp + 1 == n.size() ||
            n.find_first_not_of(L"0123456789", sp + 1) != n.npos)
            continue;
        auto p = dir / f.cFileName;
        std::ifstream in(p, std::ios::binary);
        char tail[64]{};
        WHEN(in.seekg(-64, std::ios::end).read(tail, sizeof(tail)) &&
                 std::string_view(tail, sizeof(tail)).find("\n0,0,0,End,") != std::string_view::npos &&
                 tail[63] == '\n',
             (mod = f.ftLastWriteTime, latest = p));
    } while (FindNextFileW(search, &f));
    return latest)

// Serve only the completed recording that the launcher currently lists. The URL never selects a filesystem path.
HRESULT serve_profile(ICoreWebView2Environment* env, std::wstring_view name, ICoreWebView2WebResourceResponse** out) {
    const auto file = latest_profile();
    ComPtr<IStream> stream;
    STATSTG info{};
    constexpr auto headers = L"Cache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nContent-Type: text/plain";
    if (file.empty() || file.filename().native() != name ||
        FAILED(SHCreateStreamOnFileEx(file.c_str(), STGM_READ | STGM_SHARE_DENY_WRITE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                      nullptr, &stream)) ||
        FAILED(stream->Stat(&info, STATFLAG_NONAME)) || info.cbSize.QuadPart > 24 * 1024 * 1024)
        return env->CreateWebResourceResponse(nullptr, 404, L"Unavailable", headers, out);
    return env->CreateWebResourceResponse(stream.Get(), 200, L"OK", headers, out);
}

FN(
    void profile_command(const std::wstring& cmd), auto mk = model.path; mk.replace_extension(L".profile-once");
    bool ok = true; if (!game && cmd == L"profileArm") {
        const HANDLE h = CreateFileW(mk.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        h != INVALID_HANDLE_VALUE ? (void)CloseHandle(h) : (void)(ok = GetLastError() == ERROR_FILE_EXISTS);
    } WIN32_FILE_ATTRIBUTE_DATA d{};
    bool ex = GetFileAttributesExW(mk.c_str(), GetFileExInfoStandard, &d) != FALSE;
    WHEN((!ex && GetLastError() != ERROR_FILE_NOT_FOUND) ||
             (ex && (d.nFileSizeHigh || d.nFileSizeLow ||
                     (d.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)))),
         ok = false);
    WHEN(!game && ex && ok && cmd == L"profileCancel", ex = !(ok = DeleteFileW(mk.c_str()) != FALSE));
    const auto latest = latest_profile(); bool rev_err = false; if (cmd == L"profileFolder") {
        auto* item = latest.empty() ? nullptr : ILCreateFromPathW(latest.c_str());
        rev_err = !item || FAILED(SHOpenFolderAndSelectItems(item, 0, nullptr, 0));
        WHEN(item, ILFree(item));
    } post(std::wstring(L"{\"type\":\"profileState\",\"armed\":") + jb(ex) + L",\"error\":" + jb(!ok) +
           L",\"revealError\":" + jb(rev_err) + L",\"latest\":" + quote(latest.filename().wstring()) + L"}"))
FN(void post_auto_start(const AutoStartStatus& st),
   post(std::wstring(L"{\"type\":\"autoStartState\",\"enabled\":") + jb(st.enabled) + L",\"otherPath\":" +
        jb(st.other_path) + L",\"error\":" + jb(st.error) + L"}"))
FN(void launch_status(const LaunchPlan& plan, bool prev),
   post(std::wstring(L"{\"type\":\"") + (prev ? L"preview" : L"launch") + L"\",\"command\":" + quote(plan.command) +
        L",\"routed\":" + jb(plan.routed) + L",\"error\":" + quote(plan.error) + L",\"detail\":" + quote(plan.detail) +
        L"}"))

FN(
    std::wstring display_list(const std::vector<Monitor>& displays), std::wstring list = L"[";
    for (const auto& m : displays) {
        list += (list.size() > 1 ? L"," : L"") + std::wstring(L"{\"id\":") + quote(m.selector()) + L",\"device\":" +
                quote(m.device) + L",\"name\":" + quote(m.device + L" · " + m.name) + L",\"primary\":" + jb(m.primary) +
                L",\"width\":" + std::to_wstring(m.bounds.right - m.bounds.left) + L",\"height\":" +
                std::to_wstring(m.bounds.bottom - m.bounds.top) + L",\"hz\":" +
                std::to_wstring(m.modes.desktop.RefreshRate) + L",\"modes\":";
        if (!m.modes.complete) {
            list += L"null}";
            continue;
        }
        list += L"[";
        for (const auto& md : m.modes.progressive)
            list += (list.back() != L'[' ? L",[" : L"[") + std::to_wstring(md.Width) + L"," +
                    std::to_wstring(md.Height) + L"," + std::to_wstring(md.RefreshRate) + L"]";
        list += L"]}";
    } return list +
    L"]")

FN(bool confirm_displays(const Model& next, const std::vector<Monitor>& displays, bool proceed),
   auto res = check_displays(next, displays);
   const bool accepted = proceed && !res.blocked && pending_check == res; pending_check.reset();
   if (res.issues.empty() || accepted) return true;
   std::wstring json = L"{\"type\":\"displayCheck\",\"monitors\":" + display_list(displays) + L",\"blocked\":" +
                       jb(res.blocked) + L",\"issues\":[";
   for (const auto& it : res.issues) json +=
   (json.back() != L'[' ? L"," : L"") + std::wstring(L"{\"kind\":") + quote(it.kind) + L",\"role\":" + quote(it.role) +
   L",\"device\":" + quote(it.device) + L",\"requested\":" + quote(it.requested) + L",\"suggested\":" +
   quote(it.suggested) + L",\"desktop\":" + quote(it.desktop) + L"}";
   json += L"],\"changes\":{"; for (const auto& [f, v] : res.changes)
       WHEN(res.fixable, json += (json.back() != L'{' ? L"," : L"") + quote(f) + L":" + quote(v));
   pending_check = std::move(res); post(json + L"}}"); return false)

FN(void state(bool saved = false, bool automatic = false), std::wstring fields = L"{";
   for (const auto& [k, f] : model.all_fields())
       WHEN(k != L"outputs.enabled" && k != L"outputs.customrouting",
            fields += (fields.size() > 1 ? L"," : L"") + quote(k) + L":" + quote(f.value()));
   if (automatic) return post(L"{\"type\":\"autosaved\",\"fields\":" + fields + L"}}");
   std::wstring binds = L"[", overrides;
   for (const auto& s : gd::navigation::bindings) binds +=
   (binds.size() > 1 ? L",[" : L"[") + quote(lower(s.name)) + L"," + quote(s.fallback) + L"]";
   for (const auto& n : environment_overrides()) overrides += (overrides.empty() ? L"" : L", ") + n;
   post(L"{\"type\":\"state\",\"fields\":" + fields + L"},\"bindings\":" + binds + L"],\"monitors\":" +
        display_list(probe_displays()) + L",\"path\":" + quote(model.path.wstring()) + L",\"overrides\":" +
        quote(overrides) + L",\"convert\":" + jb(!model.encoding_warning.empty()) + L",\"saved\":" + jb(saved) + L"}"))
FN(void clear_labels(), for (HWND l : labels) DestroyWindow(l); labels.clear(); KillTimer(window, 1))

FN(
    void message(const std::wstring& body), std::wistringstream input(body); std::wstring cmd, line;
    std::getline(input, cmd); const bool automatic = cmd == L"autosave"; try {
        if (cmd == L"load" || cmd == L"reload")
            return cancel_autosave(), dirty = false,
                                      WHEN(cmd == L"reload", (model = Model::open(model.path), model.prepare_studio())),
                                      sync_preview_media_from_model(), state();
        if (cmd == L"draft" || cmd == L"pauseSave" || cmd == L"resumeSave" || cmd == L"language" || cmd == L"monitors")
            return cmd == L"draft"        ? (void)(pending_save = L"autosave" + body.substr(5), dirty = true,
                                            SetTimer(window, save_timer, 650, nullptr))
                   : cmd == L"pauseSave"  ? (void)KillTimer(window, save_timer)
                   : cmd == L"resumeSave" ? WHEN(!pending_save.empty(), SetTimer(window, save_timer, 650, nullptr))
                   : cmd == L"language"
                       ? (void)std::getline(input, language)
                       : post(L"{\"type\":\"monitors\",\"monitors\":" + display_list(probe_displays()) + L"}");
        if (cmd == L"autoStartStatus" || cmd == L"autoStartEnable" || cmd == L"autoStartDisable")
            return post_auto_start(cmd == L"autoStartStatus"
                                       ? query_auto_start(studio_executable())
                                       : set_auto_start(studio_executable(), cmd == L"autoStartEnable"));
        if (cmd == L"profileFolder" || cmd == L"profileStatus" || cmd == L"profileArm" || cmd == L"profileCancel")
            return profile_command(cmd);
        if (cmd == L"identify") {
            clear_labels();
            for (const auto& m : monitors())
                if (HWND l = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC",
                                             (m.device + L"\n" + m.name).c_str(),
                                             WS_POPUP | WS_BORDER | SS_CENTER | WS_VISIBLE, m.bounds.left + 20,
                                             m.bounds.top + 20, 300, 60, nullptr, nullptr, GetModuleHandleW(nullptr),
                                             nullptr))
                    labels.push_back(l);
            return (void)SetTimer(window, 1, 3000, nullptr);
        }
        if (cmd == L"characterPreview") {
            PreviewRequest req;
            std::getline(input, req.id), std::getline(input, line);
            WHEN(line.size() == 1 && line[0] >= L'0' && line[0] <= L'2' && std::getline(input, req.path) &&
                     req.id.size() <= 16 && req.path.size() < 32767,
                 (req.slot = line[0] - L'0', pending = std::move(req), start_preview()));
            return;
        }
        if (cmd == L"previewMedia") {
            std::wstring id, field, p;
            if (std::getline(input, id) && std::getline(input, field)) {
                std::getline(input, p);
                if (id.size() <= 32 && is_preview_field(field) && model.all_fields().contains(field)) {
                    if (p.empty()) {
                        preview_media.erase(field);
                        post(L"{\"type\":\"mediaReady\",\"id\":" + quote(id) + L",\"field\":" + quote(field) +
                             L",\"ok\":true,\"mediaKind\":\"none\"}");
                    } else if (const auto* kind = preview_media_kind(field, p)) {
                        preview_media[field] = Path(p);
                        post(L"{\"type\":\"mediaReady\",\"id\":" + quote(id) + L",\"field\":" + quote(field) +
                             L",\"ok\":true,\"mediaKind\":" + quote(kind) + L"}");
                    } else {
                        preview_media.erase(field);
                        post(L"{\"type\":\"mediaReady\",\"id\":" + quote(id) + L",\"field\":" + quote(field) +
                             L",\"ok\":false,\"mediaKind\":\"none\"}");
                    }
                }
            }
            return;
        }
        if (cmd == L"checkVideo") {
            std::wstring p;
            std::getline(input, line), std::getline(input, p);
            WHEN((line.starts_with(L"backgrounds.") || line.starts_with(L"shutters.")) &&
                     model.all_fields().contains(line) && gd::backgrounds::kind(p) == gd::backgrounds::Kind::Video,
                 (video_requests[line] = std::move(p), start_video_check()));
            return;
        }
        auto file_dlg = [](wchar_t(&nm)[32768], const wchar_t* flt, DWORD extra_fl) {
            OPENFILENAMEW d{sizeof(d)};
            d.hwndOwner = window, d.lpstrFile = nm, d.nMaxFile = std::size(nm), d.lpstrFilter = flt;
            return d.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR | extra_fl, GetOpenFileNameW(&d) != FALSE;
        };
        if (cmd == L"chooseCharacter" || cmd == L"chooseBackground" || cmd == L"chooseShutter" ||
            cmd == L"chooseNote") {
            std::getline(input, line);
            static constexpr wchar_t
                media_flt[] =
                    L"Images and "
                    L"videos\0*.jpg;*.jpeg;*.png;*.bmp;*.gif;*.tif;*.tiff;*.webp;*.mp4;*.m4v;*.mov;*.wmv;*.avi;*.mkv;*."
                    L"webm\0Images\0*.jpg;*.jpeg;*.png;*.bmp;*.gif;*.tif;*.tiff;*.webp\0Videos\0*.mp4;*.m4v;*.mov;*."
                    L"wmv;*.avi;*.mkv;*.webm\0\0",
                char_flt[] =
                    L"Characters (*.model3.json, *.pmx, images)\0*.model3.json;*.pmx;*.png;*.jpg;*.jpeg;*.webp;*.gif;*."
                    L"bmp;*.tif;*.tiff\0Live2D (*.model3.json)\0*.model3.json\0MMD (*.pmx)\0*.pmx\0Images\0*.png;*.jpg;"
                    L"*.jpeg;*.webp;*.gif;*.bmp;*.tif;*.tiff\0\0",
                note_flt[] =
                    L"Images, WebP and GIF\0*.png;*.webp;*.gif;*.jpg;*.jpeg;*.bmp;*.tif;*.tiff\0Animated (WebP, GIF)\0"
                    L"*.webp;*.gif\0Static images\0*.png;*.jpg;*.jpeg;*.bmp;*.tif;*.tiff\0\0";
            struct PickerSpec {
                const wchar_t *pfx, *typ, *flt;
            };
            const PickerSpec sp = cmd == L"chooseBackground" ? PickerSpec{L"backgrounds.", L"background", media_flt}
                                  : cmd == L"chooseShutter"  ? PickerSpec{L"shutters.", L"shutter", media_flt}
                                  : cmd == L"chooseNote"     ? PickerSpec{L"notes.", L"note", note_flt}
                                                             : PickerSpec{L"characters.", L"character", char_flt};
            wchar_t name[32768]{};
            WHEN(line.starts_with(sp.pfx) && model.all_fields().contains(line) &&
                     file_dlg(name, sp.flt, OFN_PATHMUSTEXIST),
                 post(L"{\"type\":" + quote(sp.typ) + L",\"field\":" + quote(line) + L",\"path\":" + quote(name) +
                      L"}"));
            return;
        }
        if (cmd == L"diagnose" || cmd == L"chooseLog") {
            if (report.valid())
                return;
            wchar_t name[32768]{};
            if (cmd == L"chooseLog" && !file_dlg(name, L"spice2x (*.txt, *.log)\0*.txt;*.log\0\0", 0))
                return post(L"{\"type\":\"diagnoseCancelled\"}");
            WHEN(cmd == L"chooseLog", selected_log = name);
            report = std::async(std::launch::async, diagnose, model.path, selected_log);
            return (void)SetTimer(window, 2, 80, nullptr);
        }
        if (cmd == L"open")
            return (void)ShellExecuteW(window, L"open", L"notepad.exe", (L"\"" + model.path.wstring() + L"\"").c_str(),
                                       nullptr, SW_SHOW);
        const bool proceed = cmd == L"startAnyway", launch = cmd == L"start" || proceed || cmd == L"preview";
        if (!launch && !automatic && cmd != L"save")
            return;
        WHEN(automatic, cancel_autosave());
        std::wstring inst;
        WHEN(launch, std::getline(input, inst));
        Model next = model;
        while (std::getline(input, line)) {
            const auto sep = line.find(L'=');
            if (sep == line.npos)
                throw std::runtime_error("Invalid field.");
            auto id = line.substr(0, sep), val = line.substr(sep + 1);
            const auto it = next.all_fields().find(id);
            if (it == next.all_fields().end() || val.find_first_of(L"\r\n") != val.npos)
                throw std::runtime_error("Invalid field.");
            WHEN(it->second.value() != val, next.set(id, val));
        }
        next.set(L"outputs.enabled", L"1"), next.set(L"outputs.customrouting", next.needs_routing() ? L"1" : L"0");
        LaunchPlan plan;
        if (launch) {
            plan = plan_game(studio_root(), next, inst);
            if (cmd == L"preview")
                return launch_status(plan, true);
            WHEN(plan.error.empty() && (game || game_running(plan.root)), plan.error = L"launchRunning");
            if (!plan.error.empty())
                return launch_status(plan, false);
        }
        if (next.all_fields().at(L"launcher.extraflags").changed())
            if (auto err = extra_error(trim(next.get(L"launcher.extraflags"))); !err.empty())
                return post(L"{\"type\":\"invalid\",\"field\":\"launcher.extraflags\",\"reason\":" + quote(err) +
                            L",\"detail\":\"\"}");
        const auto displays = launch ? probe_displays() : monitors();
        for (const auto& iss : next.validate(displays))
            if (iss.error)
                return post(L"{\"type\":\"invalid\",\"field\":" + quote(iss.field) + L",\"detail\":" +
                            quote(iss.message) + L"}");
        if (launch && !confirm_displays(next, displays, proceed))
            return;
        cancel_autosave();
        if (!launch || next.dirty() || !model.loaded.exists || !next.encoding_warning.empty())
            next.save();
        else if (read_file(model.path) != model.loaded)
            throw std::runtime_error("The file changed on disk. Reload before launching.");
        model = std::move(next), dirty = false;
        sync_preview_media_from_model();
        if (!launch)
            return state(true, automatic);
        state(), clear_labels(), game = start_game(plan), launch_status(plan, false);
        WHEN(game, SetTimer(window, 3, 1000, nullptr));
    } catch (const std::exception& e) {
        const std::string why = e.what();
        post(L"{\"type\":\"error\",\"conflict\":" + std::wstring(jb(why.find("changed") != why.npos)) +
             L",\"detail\":" + quote(std::wstring(why.begin(), why.end())) + L"}");
    })

FN(void fail_start(),
   MessageBoxW(window,
               tr(L"The editor could not start WebView2. Install or repair Microsoft Edge WebView2 Runtime.",
                  L"编辑器无法启动 WebView2。请安装或修复 Microsoft Edge WebView2 运行时。",
                  L"編輯器無法啟動 WebView2。請安裝或修復 Microsoft Edge WebView2 執行階段。")
                   .c_str(),
               L"GITADORA", MB_ICONERROR);
   PostQuitMessage(1))

FN(void start_webview(), TaskString data; check_wv(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &data.p));
   auto profile = Path(data.p) / L"GITADORA Display Studio" / L"WebView2";
   check_wv(CreateCoreWebView2EnvironmentWithOptions(
       nullptr, profile.c_str(), nullptr,
       Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>([](HRESULT hr,
                                                                               ICoreWebView2Environment* raw) {
           if (FAILED(hr) || !raw)
               return fail_start(), S_OK;
           ComPtr<ICoreWebView2Environment> env = raw;
           const HRESULT chr = env->CreateCoreWebView2Controller(
               window,
               Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>([env](HRESULT st,
                                                                                         ICoreWebView2Controller* c) {
                   if (FAILED(st) || !c)
                       return fail_start(), S_OK;
                   try {
                       controller = c, check_wv(c->get_CoreWebView2(&webview));
                       RECT r;
                       GetClientRect(window, &r), c->put_Bounds(r);
                       ComPtr<ICoreWebView2Settings> s;
                       check_wv(webview->get_Settings(&s));
                       s->put_AreDevToolsEnabled(FALSE), s->put_AreDefaultContextMenusEnabled(FALSE),
                           s->put_IsStatusBarEnabled(FALSE), s->put_AreHostObjectsAllowed(FALSE);
                       EventRegistrationToken tok{};
                       check_wv(webview->add_NavigationStarting(
                           Callback<ICoreWebView2NavigationStartingEventHandler>([](auto*, auto* e) {
                               TaskString url;
                               return e->get_Uri(&url.p), e->put_Cancel(!url.p || url.p != page), S_OK;
                           }).Get(),
                           &tok));
                       check_wv(webview->add_NewWindowRequested(
                           Callback<ICoreWebView2NewWindowRequestedEventHandler>([](auto*, auto* e) {
                               return e->put_Handled(TRUE), S_OK;
                           }).Get(),
                           &tok));
                       check_wv(webview->AddWebResourceRequestedFilter(L"*", COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL));
                       check_wv(webview->add_WebResourceRequested(
                           Callback<ICoreWebView2WebResourceRequestedEventHandler>([env](auto*, auto* e) {
                               ComPtr<ICoreWebView2WebResourceRequest> req;
                               TaskString url;
                               e->get_Request(&req), req->get_Uri(&url.p);
                               ComPtr<IStream> strm;
                               std::wstring hdrs;
                               const auto profile_pfx = std::wstring(origin) + L"/__profile/";
                               if (url.p && std::wstring_view(url.p).starts_with(profile_pfx)) {
                                   ComPtr<ICoreWebView2WebResourceResponse> resp;
                                   const auto name = std::wstring_view(url.p).substr(profile_pfx.size());
                                   const HRESULT res = serve_profile(env.Get(), name, &resp);
                                   return SUCCEEDED(res) ? e->put_Response(resp.Get()) : res;
                               }
                               const std::wstring preview_pfx = std::wstring(origin) + L"/__preview/";
                               if (url.p && std::wstring_view(url.p).starts_with(preview_pfx)) {
                                   ComPtr<ICoreWebView2WebResourceResponse> resp;
                                   const HRESULT res = serve_preview_media(
                                       env.Get(), req.Get(), std::wstring_view(url.p).substr(preview_pfx.size()), resp);
                                   return SUCCEEDED(res) ? e->put_Response(resp.Get()) : res;
                               }
                               for (const auto& a : assets)
                                   if (url.p && std::wstring(origin) + a.path == url.p) {
                                       const auto rs = FindResourceW(nullptr, MAKEINTRESOURCEW(a.id), RT_RCDATA);
                                       WHEN(rs, strm.Attach(SHCreateMemStream(
                                                    static_cast<const BYTE*>(LockResource(LoadResource(nullptr, rs))),
                                                    SizeofResource(nullptr, rs))));
                                       hdrs = L"Content-Type: " + std::wstring(a.mime) +
                                              L"\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff";
                                       break;
                                   }
                               ComPtr<ICoreWebView2WebResourceResponse> resp;
                               const HRESULT res = env->CreateWebResourceResponse(
                                   strm.Get(), strm ? 200 : 404, strm ? L"OK" : L"Not found", hdrs.c_str(), &resp);
                               return SUCCEEDED(res) ? e->put_Response(resp.Get()) : res;
                           }).Get(),
                           &tok));
                       check_wv(webview->add_WebMessageReceived(
                           Callback<ICoreWebView2WebMessageReceivedEventHandler>([](auto*, auto* e) {
                               TaskString src, txt;
                               e->get_Source(&src.p);
                               WHEN(src.p && src.p == page && SUCCEEDED(e->TryGetWebMessageAsString(&txt.p)) && txt.p,
                                    message(txt.p));
                               return S_OK;
                           }).Get(),
                           &tok));
                       check_wv(webview->Navigate(page.c_str()));
                   } catch (...) {
                       fail_start();
                   }
                   return S_OK;
               }).Get());
           WHEN(FAILED(chr), fail_start());
           return S_OK;
       }).Get())))

FN(
    LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp),
    auto ready =
        [](auto& fut) { return fut.valid() && fut.wait_for(std::chrono::seconds(0)) == std::future_status::ready; };
    if (msg == WM_SIZE && controller) {
        RECT r;
        controller->put_IsVisible(wp != SIZE_MINIMIZED);
        WHEN(wp != SIZE_MINIMIZED && GetClientRect(hwnd, &r), controller->put_Bounds(r));
        return 0;
    } if (msg == WM_DPICHANGED) {
        const auto* r = reinterpret_cast<RECT*>(lp);
        SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER);
        return 0;
    } if (msg == WM_TIMER && wp == 1) {
        clear_labels();
        return 0;
    } if (msg == WM_TIMER && wp == video_timer && ready(video_result)) {
        KillTimer(hwnd, video_timer);
        try {
            const auto codec = video_result.get();
            WHEN(!codec.empty(), post(L"{\"type\":\"videoHint\",\"field\":" + quote(video_field) + L",\"path\":" +
                                      quote(video_path) + L",\"codec\":" + quote(codec) + L"}"));
        } catch (...) {
        }
        start_video_check();
        return 0;
    } if (msg == WM_TIMER && wp == 4 && ready(portrait)) {
        KillTimer(hwnd, 4);
        Portrait res;
        try {
            res = portrait.get();
        } catch (...) {
        }
        WHEN(!pending, post(L"{\"type\":\"portrait\",\"id\":" + quote(rendering) + L",\"scale\":" +
                            std::to_wstring(res.nativeScale) + L",\"x\":" + std::to_wstring(res.nativeX) + L",\"y\":" +
                            std::to_wstring(res.nativeY) + L",\"png\":\"" + res.png + L"\"}"));
        start_preview();
        return 0;
    } if (msg == WM_TIMER && wp == 2 && ready(report)) {
        KillTimer(hwnd, 2);
        std::wstring data = L"{\"type\":\"diagnosis\",\"facts\":{";
        try {
            for (const auto& [k, v] : report.get())
                data += (data.back() != L'{' ? L"," : L"") + quote(k) + L":" + quote(v);
        } catch (const std::exception&) {
            data += L"\"failed\":\"1\"";
        }
        post(data + L"}}");
        return 0;
    } if (msg == WM_TIMER && wp == 3 && game && WaitForSingleObject(game, 0) == WAIT_OBJECT_0) {
        DWORD code = 0;
        GetExitCodeProcess(game, &code), KillTimer(hwnd, 3), CloseHandle(game), game = nullptr;
        post(L"{\"type\":\"gameExit\",\"code\":" + std::to_wstring(code) + L"}");
        return 0;
    } if ((msg == WM_TIMER && wp == save_timer) || msg == WM_CLOSE) {
        WHEN(!pending_save.empty(), message(std::move(pending_save)));
        if (msg == WM_TIMER ||
            (dirty &&
             MessageBoxW(window, tr(L"Discard unsaved changes?", L"放弃未保存的更改？", L"捨棄未儲存的變更？").c_str(),
                         L"GITADORA", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES))
            return 0;
    } if (msg == WM_DESTROY) {
        clear_labels(), WHEN(game, CloseHandle(game)), WHEN(controller, controller->Close());
        webview.Reset(), controller.Reset(), PostQuitMessage(0);
        return 0;
    } return DefWindowProcW(hwnd, msg, wp, lp))
} // namespace

FN(
    int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR args, int show), const auto sys = GetUserDefaultUILanguage();
    WHEN(PRIMARYLANGID(sys) == LANG_CHINESE,
         language = (SUBLANGID(sys) == 2 || SUBLANGID(sys) == 4) ? L"zh-CN" : L"zh-TW");
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1; Defer co{[] { CoUninitialize(); }}; try {
        if (args && *args)
            throw std::runtime_error("Start gd-arena.exe without arguments. It uses modules/gd-arena-fix.ini.");
        model = Model::open(studio_ini(studio_root())), model.prepare_studio();
        WNDCLASSW wc{.lpfnWndProc = proc,
                     .hInstance = inst,
                     .hIcon = LoadIconW(inst, MAKEINTRESOURCEW(101)),
                     .hCursor = LoadCursorW(nullptr, IDC_ARROW),
                     .lpszClassName = L"GdArenaStudio"};
        RegisterClassW(&wc);
        window = CreateWindowW(wc.lpszClassName, L"GITADORA Display Studio", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
                               CW_USEDEFAULT, 1440, 960, nullptr, nullptr, inst, nullptr);
        if (!window)
            return 1;
        if (MONITORINFO mon{sizeof(mon)}; GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &mon)) {
            const RECT& w = mon.rcWork;
            const int dpi = GetDpiForWindow(window), cw = std::min<int>(MulDiv(1440, dpi, 96), w.right - w.left),
                      ch = std::min<int>(MulDiv(960, dpi, 96), w.bottom - w.top);
            SetWindowPos(window, nullptr, w.left + (w.right - w.left - cw) / 2, w.top + (w.bottom - w.top - ch) / 2, cw,
                         ch, SWP_NOZORDER);
        }
        ShowWindow(window,
                   (show == SW_SHOWNORMAL || show == SW_SHOW || show == SW_SHOWDEFAULT) ? SW_SHOWMAXIMIZED : show);
        try {
            start_webview();
        } catch (const std::exception&) {
            fail_start();
        }
        for (MSG m{}; GetMessageW(&m, nullptr, 0, 0) > 0;)
            TranslateMessage(&m), DispatchMessageW(&m);
        return 0;
    } catch (const std::exception& e) {
        const std::string det = e.what();
        const auto txt = tr(L"Unable to open the editor.", L"无法打开编辑器。", L"無法開啟編輯器。") + L"\n" +
                         std::wstring(det.begin(), det.end());
        return MessageBoxW(window, txt.c_str(), L"GITADORA", MB_ICONERROR), 1;
    })
#undef FN
#undef WHEN
