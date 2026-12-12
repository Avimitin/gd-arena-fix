#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace gd::characters {
struct PmxFrame {
    float sx, sy, x, y;
    PmxFrame(float w, float h, float horizontal, float vertical, float left, float bottom) {
        const float extent = std::max({std::abs(horizontal) * w, std::abs(vertical) * h, 1.f});
        sx = horizontal * .86f / extent;
        sy = vertical * .86f / extent;
        const float dx = (1 - std::abs(sx) * w) * .6f, dy = (1 - std::abs(sy) * h) * .6f;
        x = std::clamp(left, -dx, dx);
        y = std::clamp(bottom, -dy, dy);
    }
};
struct Drawables {
    int count;
    const uint8_t* flags;
    const float* opacity;
    const int* sizes;
    const float* const* xy;
};

// The game multiplies the model matrix by a fresh scene projection at
// draw time. Cache a correction in model space so the native camera can
// still translate, zoom or mirror the fitted character on subsequent frames.
struct Framing {
    float scale = 1, x = 0, y = 0;
    bool ready = false;
    bool measure(Drawables d, const float* model, const float* view) {
        if (ready)
            return true;
        if (d.count <= 0 || d.count > 65536 || !d.flags || !d.opacity || !d.sizes || !d.xy || !model || !view)
            return false;
        const float det = view[0] * view[5] - view[1] * view[4];
        if (!std::isfinite(det) || std::abs(det) < 1e-6f || view[3] != 0 || view[7] != 0 || view[15] != 1)
            return false;
        float left = 1e9f, right = -1e9f, bottom = 1e9f, top = -1e9f;
        int remaining = 4000000;
        for (int i = 0; i < d.count; i++) {
            // Match Cubism's visible flag. Hidden mask meshes and alternate
            // outfits must not change the size of the on-screen character.
            if (!(d.flags[i] & 1) || !(d.opacity[i] > .01f))
                continue;
            if (d.sizes[i] < 0 || d.sizes[i] > remaining || !d.xy[i])
                return false;
            remaining -= d.sizes[i];
            const float* p = d.xy[i];
            for (int j = 0; j < d.sizes[i]; ++j, p += 2) {
                const float u = p[0] * model[0] + p[1] * model[4] + model[12];
                const float v = p[0] * model[1] + p[1] * model[5] + model[13];
                const float px = u * view[0] + v * view[4], py = u * view[1] + v * view[5];
                if (!std::isfinite(px) || !std::isfinite(py))
                    return false;
                left = std::min(left, px);
                right = std::max(right, px);
                bottom = std::min(bottom, py);
                top = std::max(top, py);
            }
        }
        const float width = right - left, height = top - bottom;
        if (width < 1e-5f || height < 1e-5f)
            return false;
        // Clip space spans [-1,1]. Keep a margin for idle motion and
        // preserve the original placement when the model already fits.
        constexpr float limit = .92f;
        const float s = std::min(1.f, 2 * limit / std::max(width, height));
        const float room = std::max(0.f, limit - width * s * .5f);
        const float center = (left + right) * .5f;
        const float target_x = std::clamp(view[12] + center, -room, room);
        const float target_y = s < 1 ? -limit : std::clamp(view[13] + bottom, -limit, std::max(-limit, limit - height));
        const float dx = target_x - view[12] - center * s, dy = target_y - view[13] - bottom * s;
        const float tx = (dx * view[5] - dy * view[4]) / det, ty = (dy * view[0] - dx * view[1]) / det;
        if (!std::isfinite(tx) || !std::isfinite(ty) || s <= 0)
            return false;
        scale = s;
        x = tx;
        y = ty;
        ready = true;
        return true;
    }
    void apply(float* view) const {
        for (int i = 0; i < 4; i++) {
            view[12 + i] += x * view[i] + y * view[4 + i];
            view[i] *= scale;
            view[4 + i] *= scale;
        }
    }
};
} // namespace gd::characters
