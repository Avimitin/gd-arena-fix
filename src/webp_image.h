#pragma once
#include <cstdint>
#include <cstring>
#include <memory>
#include <span>
#include <stdexcept>
#include <webp/decode.h>
#include <webp/demux.h>
#include <wincodec.h>
#include <winrt/base.h>
#include <wrl/client.h>

namespace gd::webp {

inline bool has_riff_magic(std::span<const uint8_t> data) noexcept {
    return data.size() >= 12 && std::memcmp(data.data(), "RIFF", 4) == 0 &&
           std::memcmp(data.data() + 8, "WEBP", 4) == 0;
}

inline size_t riff_limit(std::span<const uint8_t> data) {
    if (!has_riff_magic(data))
        throw std::runtime_error("not a RIFF WebP buffer");
    uint32_t sz = 0;
    std::memcpy(&sz, data.data() + 4, sizeof(sz));
    if (sz < 4 || uint64_t(sz) + 8ULL > data.size())
        throw std::runtime_error("invalid or truncated RIFF WebP header");
    return 8 + static_cast<size_t>(sz);
}

using AnimDecoderPtr = std::unique_ptr<WebPAnimDecoder, decltype(&WebPAnimDecoderDelete)>;

inline AnimDecoderPtr open_decoder(std::span<const uint8_t> data, WEBP_CSP_MODE mode, WebPAnimInfo& info) {
    const size_t limit = riff_limit(data);
    WebPAnimDecoderOptions opt{};
    if (!WebPAnimDecoderOptionsInit(&opt))
        throw std::runtime_error("failed to initialize WebP decoder options");
    opt.color_mode = mode;
    WebPData wp{data.data(), limit};
    AnimDecoderPtr dec(WebPAnimDecoderNew(&wp, &opt), &WebPAnimDecoderDelete);
    if (!dec || !WebPAnimDecoderGetInfo(dec.get(), &info) || !info.canvas_width || !info.canvas_height)
        throw std::runtime_error("invalid or corrupt WebP image");
    return dec;
}

inline Microsoft::WRL::ComPtr<IWICBitmap> decode_first_frame(IWICImagingFactory* fac, std::span<const uint8_t> data,
                                                             bool rgba, UINT& out_w, UINT& out_h) {
    if (!fac)
        throw std::runtime_error("missing WIC factory");
    WebPAnimInfo info{};
    auto dec = open_decoder(data, rgba ? MODE_RGBA : MODE_BGRA, info);
    if (info.canvas_width > 16384 || info.canvas_height > 16384 ||
        uint64_t(info.canvas_width) * info.canvas_height > (64ULL << 20))
        throw std::runtime_error("unsupported WebP image dimensions");
    if (!WebPAnimDecoderHasMoreFrames(dec.get()))
        throw std::runtime_error("WebP image contains no frames");
    uint8_t* buf = nullptr;
    int ts = 0;
    if (!WebPAnimDecoderGetNext(dec.get(), &buf, &ts) || !buf)
        throw std::runtime_error("failed to decode WebP frame");
    const UINT stride = info.canvas_width * 4;
    const uint64_t total = uint64_t(stride) * info.canvas_height;
    if (total > UINT_MAX)
        throw std::runtime_error("WebP image buffer overflow");
    Microsoft::WRL::ComPtr<IWICBitmap> bmp;
    winrt::check_hresult(fac->CreateBitmapFromMemory(info.canvas_width, info.canvas_height,
                                                     rgba ? GUID_WICPixelFormat32bppRGBA : GUID_WICPixelFormat32bppBGRA,
                                                     stride, static_cast<UINT>(total), buf, &bmp));
    out_w = info.canvas_width;
    out_h = info.canvas_height;
    return bmp;
}

} // namespace gd::webp
