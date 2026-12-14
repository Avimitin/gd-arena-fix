#pragma once
#include <cmath>
#include <algorithm>
#include <cstdint>
#include <limits>

namespace gd {
inline double valid_elapsed(double dt) {
    return std::isfinite(dt) && dt > 0 ? dt : 0;
}
inline float afp_step(double dt) {
    return float(std::min(valid_elapsed(dt) * 60.0 * 0.01667666807770729, double(std::numeric_limits<float>::max())));
}
struct FractionalTicks {
    double remainder = 0;
    uint32_t advance(double dt) {
        const double amt =
            std::min(remainder + valid_elapsed(dt) * 300.0, double(std::numeric_limits<uint32_t>::max()));
        const auto whole = uint32_t(std::floor(amt + 1e-9));
        return remainder = std::max(0.0, amt - whole), whole;
    }
    void reset() {
        remainder = 0;
    }
};
struct ElapsedCounter {
    uint64_t seen = 0;
    double phase = 0;
    void reset(uint64_t f) {
        seen = f, phase = 0;
    }
    uint32_t advance(uint64_t f, double dt, double rate, bool paused) {
        if (seen == f)
            return 0;
        const bool cont = seen && seen + 1 == f;
        if (seen = f; !cont || paused)
            return 0;
        const double amt = std::min(phase + valid_elapsed(dt) * rate, double(std::numeric_limits<uint32_t>::max()));
        const auto whole = uint32_t(std::floor(amt + 1e-9));
        return phase = std::max(0.0, amt - whole), whole;
    }
};
} // namespace gd
