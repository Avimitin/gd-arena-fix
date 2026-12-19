#include "../src/config.h"
#include "../src/notes.h"
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <objbase.h>
#include <stdexcept>
#include <string>
#include <vector>
#include <wincodec.h>
#include <winrt/base.h>
#include <wrl/client.h>

using namespace gd::notes;
using Microsoft::WRL::ComPtr;
using winrt::check_hresult;

#define REQUIRE(cond)                                                                                                  \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            std::printf("FAILED at %s:%d: %s\n", __FILE__, __LINE__, #cond);                                           \
            throw std::runtime_error("test assertion failed");                                                         \
        }                                                                                                              \
    } while (false)

namespace {
struct ComInit {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool balance = false;
    ComInit() {
        if (hr == S_OK || hr == S_FALSE)
            balance = true;
        else if (hr != RPC_E_CHANGED_MODE)
            check_hresult(hr);
    }
    ~ComInit() noexcept {
        if (balance)
            CoUninitialize();
    }
};

struct BitWriter {
    std::vector<uint8_t> bytes;
    uint64_t acc = 0;
    unsigned bits = 0;

    void put(uint32_t val, unsigned count) {
        acc |= (uint64_t(val) & ((1ULL << count) - 1ULL)) << bits;
        bits += count;
        while (bits >= 8) {
            bytes.push_back(static_cast<uint8_t>(acc & 0xffu));
            acc >>= 8;
            bits -= 8;
        }
    }

    std::vector<uint8_t> finish() {
        if (bits > 0) {
            bytes.push_back(static_cast<uint8_t>(acc & 0xffu));
            acc = 0;
            bits = 0;
        }
        return bytes;
    }
};

void push_u16_le(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xffu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xffu));
}

void push_u24_le(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xffu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xffu));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xffu));
}

void push_u32_le(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xffu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xffu));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xffu));
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xffu));
}

void push_chunk(std::vector<uint8_t>& out, const char fourcc[4], std::span<const uint8_t> payload) {
    out.insert(out.end(), fourcc, fourcc + 4);
    push_u32_le(out, static_cast<uint32_t>(payload.size()));
    out.insert(out.end(), payload.begin(), payload.end());
    if ((payload.size() & 1u) != 0)
        out.push_back(0);
}

std::array<uint8_t, 4> pixel_at(const DecodedFrame& f, unsigned stride_w, unsigned x, unsigned y) {
    const size_t off = (size_t(y) * stride_w + x) * 4;
    REQUIRE(off + 4 <= f.bgra.size());
    return {f.bgra[off + 0], f.bgra[off + 1], f.bgra[off + 2], f.bgra[off + 3]};
}

std::vector<uint8_t> encode_wic_png(unsigned w, unsigned h, const std::vector<uint8_t>& bgra) {
    REQUIRE(bgra.size() == size_t(w) * h * 4);
    ComInit com;
    ComPtr<IWICImagingFactory> fac;
    ComPtr<IStream> stream;
    ComPtr<IWICBitmapEncoder> enc;
    ComPtr<IWICBitmapFrameEncode> frm;
    check_hresult(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fac)));
    check_hresult(CreateStreamOnHGlobal(nullptr, TRUE, &stream));
    check_hresult(fac->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc));
    check_hresult(enc->Initialize(stream.Get(), WICBitmapEncoderNoCache));
    check_hresult(enc->CreateNewFrame(&frm, nullptr));
    check_hresult(frm->Initialize(nullptr));
    check_hresult(frm->SetSize(w, h));
    WICPixelFormatGUID pf = GUID_WICPixelFormat32bppBGRA;
    check_hresult(frm->SetPixelFormat(&pf));
    REQUIRE(pf == GUID_WICPixelFormat32bppBGRA);
    check_hresult(frm->WritePixels(h, w * 4, static_cast<UINT>(bgra.size()), const_cast<BYTE*>(bgra.data())));
    check_hresult(frm->Commit());
    check_hresult(enc->Commit());

    STATSTG st{};
    check_hresult(stream->Stat(&st, STATFLAG_NONAME));
    std::vector<uint8_t> out(static_cast<size_t>(st.cbSize.QuadPart));
    check_hresult(stream->Seek({}, STREAM_SEEK_SET, nullptr));
    ULONG read = 0;
    check_hresult(stream->Read(out.data(), static_cast<ULONG>(out.size()), &read));
    REQUIRE(read == out.size());
    return out;
}

struct GifFrameSpec {
    uint16_t left;
    uint16_t top;
    uint16_t width;
    uint16_t height;
    uint16_t delay_cs;
    uint8_t disposal;
    bool transparent_zero;
    std::vector<uint8_t> indices;
};

std::vector<uint8_t> build_gif89a(uint16_t canvas_w, uint16_t canvas_h, std::span<const GifFrameSpec> frames) {
    std::vector<uint8_t> out{'G', 'I', 'F', '8', '9', 'a'};
    push_u16_le(out, canvas_w);
    push_u16_le(out, canvas_h);
    out.push_back(0xB3); // GCT flag=1, 4-bit color res, 16-entry GCT (2^(3+1))
    out.push_back(0x00);
    out.push_back(0x00);

    // 16-entry RGB Global Color Table:
    // 0: transparent black
    // 1: RGB(220, 30, 40) -> BGRA(40, 30, 220, 255)
    // 2: RGB(20, 180, 60) -> BGRA(60, 180, 20, 255)
    // 3: RGB(30, 90, 240) -> BGRA(240, 90, 30, 255)
    const uint8_t palette[16][3]{
        {0, 0, 0}, {220, 30, 40}, {20, 180, 60}, {30, 90, 240}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0},
        {0, 0, 0}, {0, 0, 0},     {0, 0, 0},     {0, 0, 0},     {0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0},
    };
    for (const auto& rgb : palette)
        out.insert(out.end(), std::begin(rgb), std::end(rgb));

    // NETSCAPE2.0 looping application extension
    const uint8_t netscape[]{0x21, 0xFF, 0x0B, 'N', 'E',  'T',  'S',  'C',  'A', 'P',
                             'E',  '2',  '.',  '0', 0x03, 0x01, 0x00, 0x00, 0x00};
    out.insert(out.end(), std::begin(netscape), std::end(netscape));

    for (const auto& f : frames) {
        REQUIRE(f.indices.size() == size_t(f.width) * f.height);
        REQUIRE(f.indices.size() <= 12); // Keeps 5-bit LZW codes below dictionary slot 31

        // Graphic Control Extension
        out.push_back(0x21);
        out.push_back(0xF9);
        out.push_back(0x04);
        out.push_back(static_cast<uint8_t>(((f.disposal & 7u) << 2) | (f.transparent_zero ? 1u : 0u)));
        push_u16_le(out, f.delay_cs);
        out.push_back(0x00); // transparent color index = 0
        out.push_back(0x00);

        // Image Descriptor
        out.push_back(0x2C);
        push_u16_le(out, f.left);
        push_u16_le(out, f.top);
        push_u16_le(out, f.width);
        push_u16_le(out, f.height);
        out.push_back(0x00);

        // LZW data with minimum code size = 4 (Clear = 16, EOI = 17, 5-bit codes)
        out.push_back(0x04);
        BitWriter bw;
        bw.put(16, 5);
        for (uint8_t idx : f.indices) {
            REQUIRE(idx < 16);
            bw.put(idx, 5);
        }
        bw.put(17, 5);
        const auto lzw = bw.finish();
        REQUIRE(!lzw.empty() && lzw.size() < 255);
        out.push_back(static_cast<uint8_t>(lzw.size()));
        out.insert(out.end(), lzw.begin(), lzw.end());
        out.push_back(0x00);
    }

    out.push_back(0x3B);
    return out;
}

std::vector<uint8_t> build_solid_vp8l(unsigned w, unsigned h, uint8_t b, uint8_t g, uint8_t r, uint8_t a) {
    REQUIRE(w >= 1 && h >= 1 && w <= 16384 && h <= 16384);
    BitWriter bw;
    bw.put(0x2f, 8);               // VP8L signature
    bw.put(w - 1, 14);             // width - 1
    bw.put(h - 1, 14);             // height - 1
    bw.put(a != 255 ? 1u : 0u, 1); // alpha_is_used
    bw.put(0, 3);                  // version 0
    bw.put(0, 1);                  // no transforms
    bw.put(0, 1);                  // no color cache
    bw.put(0, 1);                  // no meta-prefix codes

    auto put_single_8bit = [&](uint8_t sym) {
        bw.put(1, 1);   // is_simple = 1
        bw.put(0, 1);   // num_symbols - 1 = 0 (1 symbol -> 0 bits per pixel)
        bw.put(1, 1);   // is_first_8bits = 1
        bw.put(sym, 8); // symbol0
    };
    // Prefix trees order: Green, Red, Blue, Alpha, Distance
    put_single_8bit(g);
    put_single_8bit(r);
    put_single_8bit(b);
    put_single_8bit(a);
    bw.put(1, 1); // Distance: is_simple = 1
    bw.put(0, 1); // 1 symbol
    bw.put(0, 1); // 1-bit symbol
    bw.put(0, 1); // symbol0 = 0
    return bw.finish();
}

std::vector<uint8_t> build_single_webp(unsigned w, unsigned h, uint8_t b, uint8_t g, uint8_t r, uint8_t a) {
    const auto vp8l = build_solid_vp8l(w, h, b, g, r, a);
    std::vector<uint8_t> body{'W', 'E', 'B', 'P'};
    push_chunk(body, "VP8L", vp8l);
    std::vector<uint8_t> riff{'R', 'I', 'F', 'F'};
    push_u32_le(riff, static_cast<uint32_t>(body.size()));
    riff.insert(riff.end(), body.begin(), body.end());
    return riff;
}

struct WebpFrameSpec {
    unsigned x;
    unsigned y;
    unsigned w;
    unsigned h;
    unsigned duration_ms;
    bool dispose_bg;
    bool no_blend;
    std::array<uint8_t, 4> bgra;
};

std::vector<uint8_t> build_animated_webp(unsigned canvas_w, unsigned canvas_h, std::span<const WebpFrameSpec> frames) {
    std::vector<uint8_t> body{'W', 'E', 'B', 'P'};

    // VP8X (10 bytes): Animation (0x02) | Alpha (0x10)
    std::vector<uint8_t> vp8x{0x12, 0, 0, 0};
    push_u24_le(vp8x, canvas_w - 1);
    push_u24_le(vp8x, canvas_h - 1);
    push_chunk(body, "VP8X", vp8x);

    // ANIM (6 bytes): background color (non-zero to verify canvas still starts transparent) + loop count 0
    const uint8_t anim[6]{0x11, 0x22, 0x33, 0xff, 0x00, 0x00};
    push_chunk(body, "ANIM", anim);

    for (const auto& f : frames) {
        REQUIRE((f.x % 2) == 0 && (f.y % 2) == 0);
        std::vector<uint8_t> anmf;
        push_u24_le(anmf, f.x / 2);
        push_u24_le(anmf, f.y / 2);
        push_u24_le(anmf, f.w - 1);
        push_u24_le(anmf, f.h - 1);
        push_u24_le(anmf, f.duration_ms);
        anmf.push_back(static_cast<uint8_t>((f.dispose_bg ? 1u : 0u) | (f.no_blend ? 2u : 0u)));

        const auto vp8l = build_solid_vp8l(f.w, f.h, f.bgra[0], f.bgra[1], f.bgra[2], f.bgra[3]);
        push_chunk(anmf, "VP8L", vp8l);
        push_chunk(body, "ANMF", anmf);
    }

    std::vector<uint8_t> riff{'R', 'I', 'F', 'F'};
    push_u32_le(riff, static_cast<uint32_t>(body.size()));
    riff.insert(riff.end(), body.begin(), body.end());
    return riff;
}

template <class Fn> bool throws_any(Fn&& fn) {
    try {
        fn();
    } catch (const winrt::hresult_error&) {
        return true;
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

void test_paths_and_kind() {
    REQUIRE(kind(L"") == Kind::Original);
    REQUIRE(kind(L"C:\\notes\\red.png") == Kind::Image);
    REQUIRE(kind(L"D:\\skins\\open.WEBP") == Kind::Image);
    REQUIRE(kind(L"C:\\notes\\snare.GiF") == Kind::Image);
    REQUIRE(kind(L"C:\\notes\\tom.jpg") == Kind::Image);
    REQUIRE(kind(L"C:\\notes\\tom.jpeg") == Kind::Image);
    REQUIRE(kind(L"C:\\notes\\tom.bmp") == Kind::Image);
    REQUIRE(kind(L"C:\\notes\\tom.tif") == Kind::Image);
    REQUIRE(kind(L"C:\\notes\\tom.tiff") == Kind::Image);

    // Invalid paths: relative, video, executables, quotes/newlines, oversized
    REQUIRE(kind(L"red.png") == Kind::Invalid);
    REQUIRE(kind(L"notes\\red.webp") == Kind::Invalid);
    REQUIRE(kind(L".\\snare.gif") == Kind::Invalid);
    REQUIRE(kind(L"C:\\notes\\clip.mp4") == Kind::Invalid);
    REQUIRE(kind(L"C:\\notes\\clip.webm") == Kind::Invalid);
    REQUIRE(kind(L"C:\\notes\\bad.exe") == Kind::Invalid);
    REQUIRE(kind(L"C:\\notes\\red.png.exe") == Kind::Invalid);
    REQUIRE(kind(L"C:\\notes\\\"red\".png") == Kind::Invalid);
    REQUIRE(kind(L"C:\\notes\\red\n.png") == Kind::Invalid);
    REQUIRE(kind(L"C:\\notes\\red\r.png") == Kind::Invalid);
    const std::wstring huge = L"C:\\" + std::wstring(32768, L'a') + L".png";
    REQUIRE(kind(huge) == Kind::Invalid);

    Paths p;
    REQUIRE(!p.enabled() && !p.guitar_enabled() && !p.drum_enabled());
    p.guitar[0] = L"C:\\notes\\red.png";
    REQUIRE(p.enabled() && p.guitar_enabled() && !p.drum_enabled());
    p.guitar[0].clear();
    p.drum[3] = L"C:\\notes\\snare.webp";
    REQUIRE(p.enabled() && !p.guitar_enabled() && p.drum_enabled());
}

void test_dm_lane_mapping() {
    // 0=LeftCymbal, 1=HiHat, 2=LeftPedal, 3=Snare, 4=HighTom, 5=BassPedal, 6=LowTom, 7=FloorTom, 8=RightCymbal
    constexpr int expected[28]{
        1,  3,  5,  4,  6,  8, 0, 2, 7, // 0..8
        0,  2,  5,  7,                  // 9..12
        1,  3,  5,  4,  6,  8, 0, 2, 7, // 13..21
        -1, -1, -1, -1, -1, -1          // 22..27
    };
    REQUIRE(dm_lane_for_sprite(-100) == -1);
    REQUIRE(dm_lane_for_sprite(-1) == -1);
    for (int i = 0; i < 28; ++i)
        REQUIRE(dm_lane_for_sprite(i) == expected[i]);

    REQUIRE(gf_lane_for_index(-1) == -1);
    for (int i = 0; i < 5; ++i)
        REQUIRE(gf_lane_for_index(i) == i);
    for (int i = 5; i <= 8; ++i)
        REQUIRE(gf_lane_for_index(i) == 5);
    REQUIRE(gf_lane_for_index(9) == -1);
}

void test_quad_sizing() {
    // Degenerate inputs return original size unchanged
    REQUIRE(compute_quad_size(0.f, 16.f, 64, 64, false) == std::pair(0.f, 16.f));
    REQUIRE(compute_quad_size(-10.f, 16.f, 64, 64, false) == std::pair(-10.f, 16.f));
    REQUIRE(compute_quad_size(64.f, 0.f, 64, 64, false) == std::pair(64.f, 0.f));
    REQUIRE(compute_quad_size(64.f, 16.f, 0, 64, false) == std::pair(64.f, 16.f));
    REQUIRE(compute_quad_size(64.f, 16.f, 64, 0, false) == std::pair(64.f, 16.f));

    // Standard fret note (orig 64x16):
    // 4:1 custom bar -> exact 64x16
    auto [w1, h1] = compute_quad_size(64.f, 16.f, 256, 64, false);
    REQUIRE(w1 == 64.f && std::abs(h1 - 16.f) < 0.001f);

    // 1:1 square animated icon -> exact 64x64 without vertical squishing
    auto [w2, h2] = compute_quad_size(64.f, 16.f, 128, 128, false);
    REQUIRE(w2 == 64.f && std::abs(h2 - 64.f) < 0.001f);

    // Very tall 1:3 image -> clamped at max(orig_h * 4, orig_w * 1.5) = 96
    auto [w3, h3] = compute_quad_size(64.f, 16.f, 100, 300, false);
    REQUIRE(w3 == 64.f && std::abs(h3 - 96.f) < 0.001f);

    // Extremely thin image -> clamped to minimum 4px height
    auto [w4, h4] = compute_quad_size(64.f, 16.f, 1024, 4, false);
    REQUIRE(w4 == 64.f && std::abs(h4 - 4.f) < 0.001f);

    // Wide 5-lane Open note (orig 292x16):
    // Wide open bar (292:16) -> exact 292x16
    auto [ow1, oh1] = compute_quad_size(292.f, 16.f, 584, 32, true);
    REQUIRE(ow1 == 292.f && std::abs(oh1 - 16.f) < 0.001f);

    // 1:1 square icon on Open note -> clamped to max(16 * 4, 64) = 64px (not a 292px wall!)
    auto [ow2, oh2] = compute_quad_size(292.f, 16.f, 256, 256, true);
    REQUIRE(ow2 == 292.f && std::abs(oh2 - 64.f) < 0.001f);
}

void test_timeline() {
    AnimationTimeline tl;
    tl.build({});
    REQUIRE(tl.total_ms == 0 && tl.cumulative_ms.empty());
    REQUIRE(tl.frame_at(0.0) == 0);
    REQUIRE(tl.frame_at(1.5) == 0);
    REQUIRE(tl.frame_at(-2.0) == 0);
    REQUIRE(tl.frame_at(std::numeric_limits<double>::quiet_NaN()) == 0);
    REQUIRE(tl.frame_at(std::numeric_limits<double>::infinity()) == 0);

    // Single frame
    const DecodedFrame one[1]{{120, {}}};
    tl.build(one);
    REQUIRE(tl.total_ms == 120 && tl.cumulative_ms.size() == 1);
    REQUIRE(tl.frame_at(0.0) == 0 && tl.frame_at(0.5) == 0 && tl.frame_at(99.9) == 0);

    // Duration clamping: 0 -> 100ms, 5 -> 10ms, plus 140ms => cumulative [100, 110, 250]
    const DecodedFrame clamped[3]{{0, {}}, {5, {}}, {140, {}}};
    tl.build(clamped);
    REQUIRE(tl.total_ms == 250);
    REQUIRE(tl.cumulative_ms.size() == 3);
    REQUIRE(tl.cumulative_ms[0] == 100 && tl.cumulative_ms[1] == 110 && tl.cumulative_ms[2] == 250);

    REQUIRE(tl.frame_at(-0.05) == 0);
    REQUIRE(tl.frame_at(0.0) == 0);
    REQUIRE(tl.frame_at(0.099) == 0);
    REQUIRE(tl.frame_at(0.100) == 1);
    REQUIRE(tl.frame_at(0.109) == 1);
    REQUIRE(tl.frame_at(0.110) == 2);
    REQUIRE(tl.frame_at(0.249) == 2);
    REQUIRE(tl.frame_at(0.250) == 0);         // loop boundary
    REQUIRE(tl.frame_at(2.500 + 0.105) == 1); // 10 loops + 105 ms -> frame 1
    REQUIRE(tl.frame_at(2.500 + 0.200) == 2); // 10 loops + 200 ms -> frame 2
    REQUIRE(tl.frame_at(std::numeric_limits<double>::quiet_NaN()) == 0);
    REQUIRE(tl.frame_at(-std::numeric_limits<double>::infinity()) == 0);
}

void test_png_decode() {
    // 2x2 BGRA image with distinct colors & translucency
    const std::vector<uint8_t> src_bgra{
        10,  20,  200, 255, // (0,0) opaque red-ish
        210, 40,  15,  128, // (1,0) translucent blue-ish
        0,   255, 0,   255, // (0,1) opaque green
        0,   0,   0,   0    // (1,1) fully transparent
    };
    const auto png = encode_wic_png(2, 2, src_bgra);
    const auto anim = decode_animation_bytes(png);
    REQUIRE(anim.width == 2 && anim.height == 2);
    REQUIRE(anim.frames.size() == 1);
    REQUIRE(anim.frames[0].duration_ms == 100);
    REQUIRE(anim.frames[0].bgra == src_bgra);

    // Test max_dim aspect-preserving downscaling (16x8 -> 8x4) and decode_animation_file
    std::vector<uint8_t> wide_bgra(16 * 8 * 4, 0);
    for (size_t i = 0; i < wide_bgra.size(); i += 4) {
        wide_bgra[i + 0] = 50;
        wide_bgra[i + 1] = 150;
        wide_bgra[i + 2] = 250;
        wide_bgra[i + 3] = 255;
    }
    const auto wide_png = encode_wic_png(16, 8, wide_bgra);
    const auto scaled = decode_animation_bytes(wide_png, 8);
    REQUIRE(scaled.width == 8 && scaled.height == 4 && scaled.frames.size() == 1);
    REQUIRE(pixel_at(scaled.frames[0], 8, 3, 2) == (std::array<uint8_t, 4>{50, 150, 250, 255}));

    const auto tmp =
        std::filesystem::temp_directory_path() / (L"gd-notes-test-" + std::to_wstring(GetCurrentProcessId()) + L".png");
    struct Cleanup {
        std::filesystem::path p;
        ~Cleanup() noexcept {
            std::error_code ec;
            std::filesystem::remove(p, ec);
        }
    } cleanup{tmp};
    {
        FILE* f = nullptr;
        REQUIRE(_wfopen_s(&f, tmp.c_str(), L"wb") == 0 && f != nullptr);
        const size_t written = std::fwrite(png.data(), 1, png.size(), f);
        std::fclose(f);
        REQUIRE(written == png.size());
    }
    const auto from_disk = decode_animation_file(tmp);
    REQUIRE(from_disk.width == 2 && from_disk.height == 2 && from_disk.frames.size() == 1);
    REQUIRE(from_disk.frames[0].bgra == src_bgra);
}

void test_animated_gif_decode() {
    constexpr std::array<uint8_t, 4> kClear{0, 0, 0, 0};
    constexpr std::array<uint8_t, 4> kColor1{40, 30, 220, 255};
    constexpr std::array<uint8_t, 4> kColor2{60, 180, 20, 255};
    constexpr std::array<uint8_t, 4> kColor3{240, 90, 30, 255};

    // Case 1: Disposal 1 (keep canvas) + sub-rect overlay with transparent index 0
    {
        const GifFrameSpec specs[2]{
            {0, 0, 4, 2, 7, 1, false, {1, 1, 1, 1, 1, 1, 1, 1}},
            {2, 0, 2, 2, 13, 1, true, {0, 2, 2, 0}},
        };
        const auto gif = build_gif89a(4, 2, specs);
        const auto anim = decode_animation_bytes(gif);
        REQUIRE(anim.width == 4 && anim.height == 2);
        REQUIRE(anim.frames.size() == 2);
        REQUIRE(anim.frames[0].duration_ms == 70);
        REQUIRE(anim.frames[1].duration_ms == 130);

        for (unsigned y = 0; y < 2; ++y)
            for (unsigned x = 0; x < 4; ++x)
                REQUIRE(pixel_at(anim.frames[0], 4, x, y) == kColor1);

        // Frame 1 overlaid at (2,0): (2,0) & (3,1) were transparent index 0 so stay kColor1; (3,0) & (2,1) are kColor2
        REQUIRE(pixel_at(anim.frames[1], 4, 0, 0) == kColor1);
        REQUIRE(pixel_at(anim.frames[1], 4, 1, 1) == kColor1);
        REQUIRE(pixel_at(anim.frames[1], 4, 2, 0) == kColor1);
        REQUIRE(pixel_at(anim.frames[1], 4, 3, 1) == kColor1);
        REQUIRE(pixel_at(anim.frames[1], 4, 3, 0) == kColor2);
        REQUIRE(pixel_at(anim.frames[1], 4, 2, 1) == kColor2);
    }

    // Case 2: Disposal 2 (restore sub-rect to transparent background) + short delay (< 20ms -> 100ms default)
    {
        const GifFrameSpec specs[2]{
            {0, 0, 2, 2, 1, 2, false, {3, 3, 3, 3}},  // delay=1 (10ms < 20ms -> 100ms), dispose to bg
            {2, 0, 2, 2, 15, 1, false, {2, 2, 2, 2}}, // delay=15 (150ms) on right half
        };
        const auto gif = build_gif89a(4, 2, specs);
        const auto anim = decode_animation_bytes(gif);
        REQUIRE(anim.width == 4 && anim.height == 2);
        REQUIRE(anim.frames.size() == 2);
        REQUIRE(anim.frames[0].duration_ms == 100);
        REQUIRE(anim.frames[1].duration_ms == 150);

        REQUIRE(pixel_at(anim.frames[0], 4, 0, 0) == kColor3);
        REQUIRE(pixel_at(anim.frames[0], 4, 2, 0) == kClear);

        // Left 2x2 was disposed to transparent before Frame 1
        REQUIRE(pixel_at(anim.frames[1], 4, 0, 0) == kClear);
        REQUIRE(pixel_at(anim.frames[1], 4, 1, 1) == kClear);
        REQUIRE(pixel_at(anim.frames[1], 4, 2, 0) == kColor2);
        REQUIRE(pixel_at(anim.frames[1], 4, 3, 1) == kColor2);
    }
}

void test_webp_decode() {
    // Verify single-frame lossless WebP through static WIC path first
    {
        const auto single = build_single_webp(2, 2, 180, 90, 45, 255);
        const auto anim = decode_animation_bytes(single);
        REQUIRE(anim.width == 2 && anim.height == 2 && anim.frames.size() == 1);
        REQUIRE(pixel_at(anim.frames[0], 2, 0, 0) == (std::array<uint8_t, 4>{180, 90, 45, 255}));
    }

    // Case 1: 2-frame Animated WebP (80ms & 140ms) with straight-alpha source-over blending
    {
        const WebpFrameSpec specs[2]{
            {0, 0, 4, 4, 80, false, true, {200, 40, 20, 255}}, // Frame 0: full 4x4 opaque blue-ish
            {2, 0, 2, 4, 140, false, false, {0, 0, 255, 128}}, // Frame 1: right 2x4 50% red alpha-blended
        };
        const auto webp = build_animated_webp(4, 4, specs);
        const auto anim = decode_animation_bytes(webp);
        REQUIRE(anim.width == 4 && anim.height == 4);
        REQUIRE(anim.frames.size() == 2);
        REQUIRE(anim.frames[0].duration_ms == 80);
        REQUIRE(anim.frames[1].duration_ms == 140);

        constexpr std::array<uint8_t, 4> kBase{200, 40, 20, 255};
        REQUIRE(pixel_at(anim.frames[0], 4, 0, 0) == kBase);
        REQUIRE(pixel_at(anim.frames[0], 4, 3, 3) == kBase);

        // Left half of Frame 1 untouched
        REQUIRE(pixel_at(anim.frames[1], 4, 0, 0) == kBase);
        REQUIRE(pixel_at(anim.frames[1], 4, 1, 3) == kBase);

        // Right half of Frame 1: src=(0,0,255,128) over dst=(200,40,20,255)
        // da_rem = 255 * 127 / 255 = 127, out_a = 255
        // B = (0*128 + 200*127)/255 = 99, G = (0*128 + 40*127)/255 = 19, R = (255*128 + 20*127)/255 = 137
        const auto blended = pixel_at(anim.frames[1], 4, 2, 1);
        REQUIRE(std::abs(int(blended[0]) - 99) <= 1 && std::abs(int(blended[1]) - 19) <= 1 &&
                std::abs(int(blended[2]) - 137) <= 1 && blended[3] == 255);
    }

    // Case 2: 2-frame Animated WebP (80ms & 140ms) with background disposal (dispose_bg = true)
    {
        const WebpFrameSpec specs[2]{
            {0, 0, 2, 2, 80, true, true, {0, 255, 0, 255}},    // Frame 0: left 2x2 green, dispose to transparent
            {2, 0, 2, 2, 140, false, true, {0, 255, 255, 255}} // Frame 1: right 2x2 yellow
        };
        const auto webp = build_animated_webp(4, 2, specs);
        const auto anim = decode_animation_bytes(webp);
        REQUIRE(anim.width == 4 && anim.height == 2);
        REQUIRE(anim.frames.size() == 2);
        REQUIRE(anim.frames[0].duration_ms == 80);
        REQUIRE(anim.frames[1].duration_ms == 140);

        constexpr std::array<uint8_t, 4> kClear{0, 0, 0, 0};
        constexpr std::array<uint8_t, 4> kGreen{0, 255, 0, 255};
        constexpr std::array<uint8_t, 4> kYellow{0, 255, 255, 255};

        REQUIRE(pixel_at(anim.frames[0], 4, 0, 0) == kGreen);
        REQUIRE(pixel_at(anim.frames[0], 4, 2, 0) == kClear);

        REQUIRE(pixel_at(anim.frames[1], 4, 0, 0) == kClear);
        REQUIRE(pixel_at(anim.frames[1], 4, 1, 1) == kClear);
        REQUIRE(pixel_at(anim.frames[1], 4, 2, 0) == kYellow);
        REQUIRE(pixel_at(anim.frames[1], 4, 3, 1) == kYellow);
    }
}

void test_malformed_inputs_and_runtime_guards() {
    REQUIRE(throws_any([] { decode_animation_bytes({}); }));
    const uint8_t garbage[]{0x01, 0x02, 0x03, 0x04, 0x05};
    REQUIRE(throws_any([&] { decode_animation_bytes(garbage); }));

    // Out-of-bounds ANMF rectangle must be rejected
    const WebpFrameSpec oob_spec[1]{{2, 0, 4, 2, 80, false, true, {255, 255, 255, 255}}};
    const auto bad_webp = build_animated_webp(4, 2, oob_spec);
    REQUIRE(throws_any([&] { decode_animation_bytes(bad_webp); }));

    // Truncated RIFF WebP must be rejected
    std::vector<uint8_t> truncated(bad_webp.begin(), bad_webp.begin() + 20);
    REQUIRE(throws_any([&] { decode_animation_bytes(truncated); }));

    // Runtime scope & substitution no-op safety outside game context
    {
        GuitarNoteScope outer(0, 2);
        {
            GuitarNoteScope inner(1, 5);
            REQUIRE(inner.prev_player == 0 && inner.prev_lane == 2);
        }
        REQUIRE(outer.prev_player == -1 && outer.prev_lane == -1);
    }
    auto* dummy = reinterpret_cast<IDirect3DBaseTexture9*>(uintptr_t(0x1000));
    REQUIRE(substitute(dummy) == dummy);
    reset();
    REQUIRE(substitute(nullptr) == nullptr);
}

void test_hit_effect_config_age_and_reset() {
    // 1. [notes] GuitarHitEffect & DrumHitEffect parsing via gd::read_config
    const auto dir = std::filesystem::temp_directory_path() / "gd_hit_effect_test";
    std::filesystem::create_directories(dir);
    const auto ini_path = dir / "hit_effect_test.ini";
    const auto gf_webp = dir / L"\u7279\u6548 gf_hit.webp";
    const auto dm_webp = dir / "dm_hit.webp";
    {
        const WebpFrameSpec specs[2]{
            {0, 0, 2, 2, 80, false, true, {255, 0, 0, 255}},
            {0, 0, 2, 2, 120, false, true, {0, 255, 0, 255}},
        };
        const auto webp = build_animated_webp(2, 2, specs);
        std::ofstream f(gf_webp, std::ios::binary);
        f.write(reinterpret_cast<const char*>(webp.data()), static_cast<std::streamsize>(webp.size()));
    }
    {
        std::ofstream ini(ini_path, std::ios::binary | std::ios::trunc);
        const uint8_t bom[2]{0xFF, 0xFE};
        ini.write(reinterpret_cast<const char*>(bom), 2);
    }
    REQUIRE(WritePrivateProfileStringW(L"notes", L"GuitarHitEffect", gf_webp.c_str(), ini_path.c_str()) != 0);
    REQUIRE(WritePrivateProfileStringW(L"notes", L"DrumHitEffect", dm_webp.c_str(), ini_path.c_str()) != 0);

    const gd::Config parsed = gd::read_config(ini_path.c_str());
    REQUIRE(parsed.guitar_hit_effect == gf_webp.wstring());
    REQUIRE(parsed.drum_hit_effect == dm_webp.wstring());
    REQUIRE(parsed.guitar_hit_effect_enabled());
    REQUIRE(parsed.drum_hit_effect_enabled());
    REQUIRE(parsed.hit_effects_enabled());

    // 2. Animation frame selection keyed to effect age (short_age & long_age)
    {
        AnimationTimeline static_tl;
        std::vector<DecodedFrame> one_frame(1);
        one_frame[0].duration_ms = 100;
        static_tl.build(one_frame);
        for (int age = 0; age <= 12; ++age) {
            REQUIRE(hit_effect_frame_index(static_tl, age, false) == 0);
            REQUIRE(hit_effect_frame_index(static_tl, age, true) == 0);
        }

        AnimationTimeline anim_tl;
        std::vector<DecodedFrame> eight_frames(8);
        for (auto& fr : eight_frames)
            fr.duration_ms = 100;
        anim_tl.build(eight_frames);
        REQUIRE(anim_tl.total_ms == 800);

        // Short burst age: 1..8 maps cleanly across frames 0..7
        REQUIRE(hit_effect_frame_index(anim_tl, 0, false) == 0);
        for (int age = 1; age <= 8; ++age)
            REQUIRE(hit_effect_frame_index(anim_tl, age, false) == static_cast<size_t>(age - 1));
        REQUIRE(hit_effect_frame_index(anim_tl, 99, false) == 7);

        // Long hold age: 1..12 advances monotonically from start to end frame
        REQUIRE(hit_effect_frame_index(anim_tl, 1, true) == 0);
        REQUIRE(hit_effect_frame_index(anim_tl, 6, true) == 3);
        REQUIRE(hit_effect_frame_index(anim_tl, 12, true) == 7);
        REQUIRE(hit_effect_frame_index(anim_tl, 20, true) == 7);
    }

    // 3. 3D AFP texture name parsing & runtime/reset guards
    REQUIRE(parse_hit_effect_afp_texture("GDG_ATK100_00_00") == 0);
    REQUIRE(parse_hit_effect_afp_texture("GDG_ATK100_00_07") == 7);
    REQUIRE(parse_hit_effect_afp_texture("GDG_ATK100_02_03") == 11);
    REQUIRE(parse_hit_effect_afp_texture("GDG_ATK100_01_02") == 16);
    REQUIRE(parse_hit_effect_afp_texture("GDG_ATK100_03_00") == 16);
    REQUIRE(parse_hit_effect_afp_texture("DGM_ATK098_06_00") == 16);
    REQUIRE(parse_hit_effect_afp_texture("DGM_SHUTTER098_00") == -1);
    REQUIRE(parse_hit_effect_afp_texture(nullptr) == -1);
    REQUIRE(hit_effect_afp_tex_id(0) == kHitEffectAfpTexBase);
    REQUIRE(hit_effect_afp_tex_id(11) == kHitEffectAfpTexBase + 11u);
    REQUIRE(hit_effect_afp_tex_id(16) == kHitEffectAfpSuppressTexId);

    gd::config = parsed;
    HitLeafCustom leaf_out{};
    REQUIRE(inspect_hit_effect_leaf(nullptr, leaf_out) == HitLeafResult::Native);
    REQUIRE(!hit_effect_afp_ready());
    unsigned w = 1, h = 1;
    REQUIRE(hit_effect_afp_texture(kHitEffectAfpTexBase, nullptr, w, h) == nullptr);
    REQUIRE(w == 0 && h == 0);

    reset();
    gd::config = {};
    REQUIRE(!gd::config.hit_effects_enabled());

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}
} // namespace

int wmain() {
    try {
        test_paths_and_kind();
        test_dm_lane_mapping();
        test_quad_sizing();
        test_timeline();
        test_png_decode();
        test_animated_gif_decode();
        test_webp_decode();
        test_malformed_inputs_and_runtime_guards();
        test_hit_effect_config_age_and_reset();
    } catch (const winrt::hresult_error& e) {
        std::printf("HRESULT error: %08lx\n", static_cast<long>(e.code()));
        return 1;
    } catch (const std::exception& e) {
        std::printf("Exception: %s\n", e.what());
        return 1;
    }
    std::printf("PASS: custom notes tests\n");
    return 0;
}
