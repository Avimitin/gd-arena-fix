#include "../src/backgrounds.h"
#include "../src/shutters.h"
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>
#include <wincodec.h>
#include <winrt/base.h>
#include <wrl/client.h>

namespace gd::shutters {
backgrounds::Frame load_shutter_image(const wchar_t* file);
} // namespace gd::shutters

namespace {
using namespace gd::shutters;
using Microsoft::WRL::ComPtr;
using winrt::check_hresult;

void require(bool ok, const char* msg = "shutters test failed") {
    if (!ok)
        throw std::runtime_error(msg);
}

bool near_eq(float a, float b, float eps = 1e-5f) {
    return std::abs(a - b) <= eps;
}

bool near_uv(const UvRect& a, const UvRect& b, float eps = 1e-5f) {
    return near_eq(a.u0, b.u0, eps) && near_eq(a.v0, b.v0, eps) && near_eq(a.u1, b.u1, eps) && near_eq(a.v1, b.v1, eps);
}

void test_resolve_priority() {
    Paths p;
    require(!p.enabled(), "empty paths should be disabled");
    for (bool drum : {false, true})
        for (bool sudden : {false, true})
            require(p.resolve(drum, sudden).empty(), "empty paths should resolve to empty");

    for (size_t i = 0; i < keys.size(); ++i) {
        Paths single;
        single.values[i] = L"C:\\shutter.png";
        require(single.enabled(), "any populated key should enable shutters");
    }

    p.values[SharedBoard] = L"C:\\board.png";
    require(p.enabled());
    require(p.resolve(false, false) == L"C:\\board.png");
    require(p.resolve(false, true) == L"C:\\board.png");
    require(p.resolve(true, false) == L"C:\\board.png");
    require(p.resolve(true, true) == L"C:\\board.png");

    p.values[SharedHidden] = L"C:\\hidden.png";
    require(p.resolve(false, false) == L"C:\\hidden.png");
    require(p.resolve(true, false) == L"C:\\hidden.png");
    require(p.resolve(false, true) == L"C:\\board.png");
    require(p.resolve(true, true) == L"C:\\board.png");

    p.values[SharedSudden] = L"C:\\sudden.png";
    require(p.resolve(false, false) == L"C:\\hidden.png");
    require(p.resolve(true, false) == L"C:\\hidden.png");
    require(p.resolve(false, true) == L"C:\\sudden.png");
    require(p.resolve(true, true) == L"C:\\sudden.png");

    p.values[GuitarBoard] = L"C:\\guitar.png";
    require(p.resolve(false, false) == L"C:\\guitar.png");
    require(p.resolve(false, true) == L"C:\\guitar.png");
    require(p.resolve(true, false) == L"C:\\hidden.png");
    require(p.resolve(true, true) == L"C:\\sudden.png");

    p.values[DrumBoard] = L"C:\\drum.png";
    require(p.resolve(false, false) == L"C:\\guitar.png");
    require(p.resolve(false, true) == L"C:\\guitar.png");
    require(p.resolve(true, false) == L"C:\\drum.png");
    require(p.resolve(true, true) == L"C:\\drum.png");

    p.values[GuitarHidden] = L"C:\\gf_hidden.png";
    require(p.resolve(false, false) == L"C:\\gf_hidden.png");
    require(p.resolve(false, true) == L"C:\\guitar.png");

    p.values[GuitarSudden] = L"C:\\gf_sudden.png";
    require(p.resolve(false, false) == L"C:\\gf_hidden.png");
    require(p.resolve(false, true) == L"C:\\gf_sudden.png");

    p.values[DrumHidden] = L"C:\\dm_hidden.png";
    require(p.resolve(true, false) == L"C:\\dm_hidden.png");
    require(p.resolve(true, true) == L"C:\\drum.png");

    p.values[DrumSudden] = L"C:\\dm_sudden.png";
    require(p.resolve(false, false) == L"C:\\gf_hidden.png");
    require(p.resolve(false, true) == L"C:\\gf_sudden.png");
    require(p.resolve(true, false) == L"C:\\dm_hidden.png");
    require(p.resolve(true, true) == L"C:\\dm_sudden.png");
}

void test_kind_validation() {
    require(kind(L"") == Kind::Invalid, "empty shutter path should be invalid");
    for (const wchar_t* ext : {L".png", L".PNG", L".jpg", L".JpG", L".jpeg", L".JPEG", L".webp", L".WeBp", L".gif",
                               L".GIF", L".bmp", L".BMP", L".tif", L".TIF", L".tiff", L".TIFF"}) {
        require(kind(std::wstring(L"C:\\shutters\\board") + ext) == Kind::Image);
        require(kind(std::wstring(L"board") + ext) == Kind::Invalid);
        require(kind(std::wstring(L"shutters\\board") + ext) == Kind::Invalid);
    }
    for (const wchar_t* ext :
         {L".mp4", L".MP4", L".m4v", L".mov", L".MOV", L".wmv", L".avi", L".mkv", L".webm", L".WEBM"}) {
        require(kind(std::wstring(L"D:\\shutters\\loop") + ext) == Kind::Video);
        require(kind(std::wstring(L"loop") + ext) == Kind::Invalid);
        require(kind(std::wstring(L".\\loop") + ext) == Kind::Invalid);
    }
    for (const wchar_t* bad :
         {L"C:\\shutters\\board.exe", L"C:\\shutters\\board.png.exe", L"C:\\shutters\\board.pmx",
          L"C:\\shutters\\board.model3.json", L"C:\\shutters\\bad\"quote.png", L"C:\\shutters\\bad\nline.mp4"})
        require(kind(bad) == Kind::Invalid);
}

void test_cover_uv() {
    // 16:9 landscape -> 1:3 GF board (360x1080): crop left & right
    const auto gf_16_9 = cover_uv(1920, 1080, 360.f, 1080.f);
    require(near_uv(gf_16_9, {0.40625f, 0.f, 0.59375f, 1.f}), "16:9 -> 1:3 UV mismatch");
    require(near_eq((gf_16_9.u1 - gf_16_9.u0) * 1920.f, 360.f, 1e-2f));

    // 9:16 portrait -> 1:3 GF board (360x1080): still wider than 1:3, crop left & right
    const auto gf_9_16 = cover_uv(1080, 1920, 360.f, 1080.f);
    require(near_uv(gf_9_16, {11.f / 54.f, 0.f, 43.f / 54.f, 1.f}), "9:16 -> 1:3 UV mismatch");
    require(near_eq(((gf_9_16.u1 - gf_9_16.u0) * 1080.f) / ((gf_9_16.v1 - gf_9_16.v0) * 1920.f), 360.f / 1080.f));

    // 9:16 portrait -> 13:18 DM board (780x1080): source taller than DM board, crop top & bottom
    const auto dm_9_16 = cover_uv(1080, 1920, 780.f, 1080.f);
    require(near_uv(dm_9_16, {0.f, 23.f / 208.f, 1.f, 185.f / 208.f}), "9:16 -> 13:18 UV mismatch");
    require(near_eq(((dm_9_16.u1 - dm_9_16.u0) * 1080.f) / ((dm_9_16.v1 - dm_9_16.v0) * 1920.f), 780.f / 1080.f));

    // 1:1 square -> 13:18 DM board (780x1080): crop left & right
    const auto dm_1_1 = cover_uv(1000, 1000, 780.f, 1080.f);
    require(near_uv(dm_1_1, {5.f / 36.f, 0.f, 31.f / 36.f, 1.f}), "1:1 -> 13:18 UV mismatch");

    // Exact aspect ratio match + negative destination extents
    require(near_uv(cover_uv(360, 1080, 360.f, 1080.f), {0.f, 0.f, 1.f, 1.f}), "exact match UV mismatch");
    require(near_uv(cover_uv(1560, 2160, 780.f, 1080.f), {0.f, 0.f, 1.f, 1.f}), "scaled exact match UV mismatch");
    require(near_uv(cover_uv(1920, 1080, -360.f, -1080.f), gf_16_9), "negative dst UV mismatch");

    // Zero / degenerate / NaN / Inf edge cases
    const UvRect full{0.f, 0.f, 1.f, 1.f};
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    require(near_uv(cover_uv(0, 1080, 360.f, 1080.f), full));
    require(near_uv(cover_uv(1920, 0, 360.f, 1080.f), full));
    require(near_uv(cover_uv(1920, 1080, 0.f, 1080.f), full));
    require(near_uv(cover_uv(1920, 1080, 360.f, 0.f), full));
    require(near_uv(cover_uv(1920, 1080, 1e-6f, 1080.f), full));
    require(near_uv(cover_uv(1920, 1080, nan, 1080.f), full));
    require(near_uv(cover_uv(1920, 1080, 360.f, inf), full));
}

void write_test_png(const std::filesystem::path& path, UINT w, UINT h, const std::vector<uint8_t>& bgra) {
    ComPtr<IWICImagingFactory> fac;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> enc;
    ComPtr<IWICBitmapFrameEncode> frm;
    auto fmt = GUID_WICPixelFormat32bppBGRA;
    check_hresult(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fac)));
    check_hresult(fac->CreateStream(&stream));
    check_hresult(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE));
    check_hresult(fac->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc));
    check_hresult(enc->Initialize(stream.Get(), WICBitmapEncoderNoCache));
    check_hresult(enc->CreateNewFrame(&frm, nullptr));
    check_hresult(frm->Initialize(nullptr));
    check_hresult(frm->SetSize(w, h));
    check_hresult(frm->SetPixelFormat(&fmt));
    require(fmt == GUID_WICPixelFormat32bppBGRA, "PNG encoder rejected 32bppBGRA");
    check_hresult(frm->WritePixels(h, w * 4, UINT(bgra.size()), const_cast<BYTE*>(bgra.data())));
    check_hresult(frm->Commit());
    check_hresult(enc->Commit());
}

void test_png_alpha_loader() {
    struct Com {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        ~Com() {
            if (SUCCEEDED(hr))
                CoUninitialize();
        }
    } com;

    wchar_t tmp_dir[MAX_PATH]{};
    require(GetTempPathW(MAX_PATH, tmp_dir) > 0, "GetTempPathW failed");
    const auto base = std::filesystem::path(tmp_dir) / (L"gd_shutter_test_" + std::to_wstring(GetCurrentProcessId()));
    const auto alpha_png = base.wstring() + L"_alpha.png";
    const auto tall_png = base.wstring() + L"_tall.png";
    struct Cleanup {
        std::filesystem::path a, b;
        ~Cleanup() {
            std::error_code ec;
            std::filesystem::remove(a, ec);
            std::filesystem::remove(b, ec);
        }
    } cleanup{alpha_png, tall_png};

    // 4x2 transparent PNG with straight-alpha colors where RGB > Alpha (would be clobbered by PBGRA premultiplication)
    std::vector<uint8_t> src(4 * 2 * 4, 0);
    // Pixel (0, 0): straight-alpha semi-transparent (B=40, G=120, R=200, A=64)
    src[0] = 40, src[1] = 120, src[2] = 200, src[3] = 64;
    // Pixel (1, 0): fully transparent with non-zero RGB (B=77, G=88, R=99, A=0)
    src[4] = 77, src[5] = 88, src[6] = 99, src[7] = 0;
    // Pixel (2, 0): opaque (B=250, G=180, R=90, A=255)
    src[8] = 250, src[9] = 180, src[10] = 90, src[11] = 255;
    // Pixel (3, 1): low-alpha bright pixel (B=255, G=240, R=220, A=16)
    src[28] = 255, src[29] = 240, src[30] = 220, src[31] = 16;

    write_test_png(alpha_png, 4, 2, src);
    const auto decoded = load_shutter_image(alpha_png.c_str());
    require(decoded.width == 4 && decoded.height == 2 && decoded.pixels.size() == src.size(),
            "decoded PNG dimensions mismatch");
    require(decoded.pixels[0] == 40 && decoded.pixels[1] == 120 && decoded.pixels[2] == 200 && decoded.pixels[3] == 64,
            "straight-alpha semi-transparent BGRA not preserved");
    require(decoded.pixels[7] == 0, "fully transparent alpha not preserved");
    require(decoded.pixels[8] == 250 && decoded.pixels[9] == 180 && decoded.pixels[10] == 90 &&
                decoded.pixels[11] == 255,
            "opaque BGRA not preserved");
    require(decoded.pixels[28] == 255 && decoded.pixels[29] == 240 && decoded.pixels[30] == 220 &&
                decoded.pixels[31] == 16,
            "low-alpha straight RGB was premultiplied or altered");

    // Portrait >1920 image downscales to max_dim == 1920 while preserving portrait aspect ratio (no 16:9 crop!)
    std::vector<uint8_t> tall(1200 * 2400 * 4, 128);
    write_test_png(tall_png, 1200, 2400, tall);
    const auto scaled = load_shutter_image(tall_png.c_str());
    require(scaled.width == 960 && scaled.height == 1920 && scaled.pixels.size() == 960u * 1920u * 4u,
            "oversized portrait shutter image did not preserve aspect ratio");

    // Real repository PNG asset with alpha channel (rank.png)
    std::error_code ec;
    const auto repo_png =
        std::filesystem::weakly_canonical(std::filesystem::path(__FILE__), ec).parent_path().parent_path() /
        L"src/config_editor/ui/textures/rank.png";
    require(std::filesystem::is_regular_file(repo_png, ec), "rank.png fixture not found");
    const auto rank = load_shutter_image(repo_png.c_str());
    require(rank.width > 0 && rank.height > 0 && rank.width <= 1920 && rank.height <= 1920,
            "rank.png dimensions out of bounds");
    require(rank.pixels.size() == size_t(rank.width) * rank.height * 4, "rank.png byte count mismatch");
    bool saw_transparent = false, saw_translucent = false, saw_opaque = false;
    for (size_t i = 0; i < rank.pixels.size(); i += 4) {
        const uint8_t a = rank.pixels[i + 3];
        saw_transparent |= (a == 0);
        saw_translucent |= (a > 0 && a < 255);
        saw_opaque |= (a == 255);
    }
    require((saw_transparent || saw_translucent) && saw_opaque, "rank.png alpha channel was lost");
}
} // namespace

int wmain() {
    try {
        test_resolve_priority();
        test_kind_validation();
        test_cover_uv();
        test_png_alpha_loader();
    } catch (const winrt::hresult_error& e) {
        std::printf("HRESULT %08lx\n", long(e.code()));
        return 1;
    } catch (const std::exception& e) {
        std::printf("%s\n", e.what());
        return 1;
    }
    return 0;
}
