#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include "timing_math.h"

namespace gd {
struct AnimationClock {
    uint64_t seen = 0;
    double phase = 0;
    unsigned advance(uint64_t f, double dt, bool restart = false) {
        if (seen == f && !restart)
            return 0;
        if (restart || !seen || seen + 1 != f)
            return seen = f, phase = 0, 1;
        seen = f;
        const double amt = std::min(phase + valid_elapsed(dt) * 60.0, double(UINT32_MAX));
        const auto cnt = unsigned(std::floor(amt + 1e-9));
        return phase = std::max(0.0, amt - cnt), cnt;
    }
};
inline int effect_counter(int v, unsigned t) {
    return (!t || !v) ? v : (v >= 8 || uint64_t(t) >= uint64_t(9 - int64_t(v)) ? 0 : v + int(t));
}
inline uint64_t sprite_steps(int32_t bef, uint32_t ticks, int32_t thr) {
    constexpr uint64_t cyc = uint64_t(1) << 32, half = cyc / 2;
    const auto pfx = [&](uint64_t n) {
        const uint64_t s = uint32_t(thr);
        return thr >= 0 ? (n <= s ? uint64_t(0) : std::min(n, half) - std::min(n, s))
                        : std::min(n, half) + (n > s ? n - s : 0);
    };
    const auto cnt = [&](uint64_t n) { return (n / cyc) * pfx(cyc) + pfx(n % cyc); };
    const uint64_t s = uint64_t(uint32_t(bef)) + 1;
    return cnt(s + ticks) - cnt(s);
}
} // namespace gd
