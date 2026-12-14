#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace gd {
struct NoteClock {
    static constexpr double ticks_per_second = 300.0, max_correction = ticks_per_second * 0.025, tau = 0.040,
                            max_elapsed = 0.100, held_reanchor = 0.100;
    uint64_t frame = 0;
    bool has_frame = false, initialized = false;
    double output = 0, raw = 0, held = 0;
    void reset() {
        frame = 0, has_frame = initialized = false, output = raw = held = 0;
    }
    double advance(uint64_t serial, double raw_ticks, double dt) {
        if (has_frame && serial == frame && raw_ticks == raw)
            return output;
        const bool seq = has_frame && frame != UINT64_MAX && serial == frame + 1;
        has_frame = true, frame = serial;
        if (!std::isfinite(raw_ticks) || raw_ticks < 0)
            return initialized = false, output;
        if (!initialized || !seq || raw_ticks == 0 || !std::isfinite(dt) || dt <= 0 || dt >= max_elapsed ||
            raw_ticks < raw || raw_ticks - raw > 75.0)
            return output = raw = raw_ticks, held = 0, initialized = true, output;
        held = raw_ticks == raw ? held + dt : 0, raw = raw_ticks;
        if (held >= held_reanchor - 1e-9)
            return output = raw_ticks;
        const double pred = output + ticks_per_second * dt;
        output = pred + (raw_ticks - pred) * (-std::expm1(-dt / tau));
        return output =
                   std::max(std::max(0.0, raw_ticks - max_correction), std::min(output, raw_ticks + max_correction));
    }
};
} // namespace gd
