#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace gd::characters {
struct PmxFrame {
    float sx, sy, x, y;
    PmxFrame(float w, float h, float horiz, float vert, float left, float bottom) {
        const float ext = std::max({std::abs(horiz) * w, std::abs(vert) * h, 1.f});
        sx = horiz * .86f / ext, sy = vert * .86f / ext;
        const float dx = (1 - std::abs(sx) * w) * .6f, dy = (1 - std::abs(sy) * h) * .6f;
        x = std::clamp(left, -dx, dx), y = std::clamp(bottom, -dy, dy);
    }
};
struct Drawables {
    int count;
    const uint8_t* flags;
    const float* opacity;
    const int* sizes;
    const float* const* xy;
};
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
        int rem = 4000000;
        for (int i = 0; i < d.count; ++i) {
            if (!(d.flags[i] & 1) || !(d.opacity[i] > .01f))
                continue;
            if (d.sizes[i] < 0 || d.sizes[i] > rem || !d.xy[i])
                return false;
            rem -= d.sizes[i];
            const float* p = d.xy[i];
            for (int j = 0; j < d.sizes[i]; ++j, p += 2) {
                const float u = p[0] * model[0] + p[1] * model[4] + model[12],
                            v = p[0] * model[1] + p[1] * model[5] + model[13];
                const float px = u * view[0] + v * view[4], py = u * view[1] + v * view[5];
                if (!std::isfinite(px) || !std::isfinite(py))
                    return false;
                left = std::min(left, px), right = std::max(right, px), bottom = std::min(bottom, py),
                top = std::max(top, py);
            }
        }
        const float w = right - left, h = top - bottom;
        if (w < 1e-5f || h < 1e-5f)
            return false;
        constexpr float lim = .92f;
        const float s = std::min(1.f, 2 * lim / std::max(w, h)), room = std::max(0.f, lim - w * s * .5f),
                    cx = (left + right) * .5f, tx0 = std::clamp(view[12] + cx, -room, room),
                    ty0 = s < 1 ? -lim : std::clamp(view[13] + bottom, -lim, std::max(-lim, lim - h));
        const float dx = tx0 - view[12] - cx * s, dy = ty0 - view[13] - bottom * s;
        const float tx = (dx * view[5] - dy * view[4]) / det, ty = (dy * view[0] - dx * view[1]) / det;
        return std::isfinite(tx) && std::isfinite(ty) && s > 0 && (scale = s, x = tx, y = ty, ready = true);
    }
    void apply(float* view) const {
        for (int i = 0; i < 4; ++i)
            view[12 + i] += x * view[i] + y * view[4 + i], view[i] *= scale, view[4 + i] *= scale;
    }
};
} // namespace gd::characters
