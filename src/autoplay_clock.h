#pragma once
#include "timing_math.h"
#include <vector>

namespace gd {
// AUTOPLAY ORs marked hits into bit 0 of a per-player 15-tick Wailing queue.
// Multiple hits can arrive within one authored tick at high refresh rates.
class AutoplayClock {
    static constexpr unsigned delay = 15;
    static constexpr uint32_t queue_bits = (1U << delay) - 1;
    static constexpr double epsilon = 1e-9; // rounding at exact tick boundaries
    std::vector<double> ages;
    uint32_t published = 0;
    uint64_t last_serial = 0;

  public:
    unsigned advance(uint32_t& mask, uint64_t serial, double elapsed) {
        mask &= queue_bits;
        const bool next = serial > last_serial && serial - last_serial == 1;
        if (serial < last_serial || (mask & published) != published) {
            // A new scene epoch or native queue reset invalidates private history.
            // Import any bits the current player actually has below.
            ages.clear();
            published = 0;
        }
        last_serial = serial;
        const auto incoming = mask & ~published;
        // Missing frames contribute no known elapsed interval. Keep the precise
        // deadlines, including separate marks represented by the same native bit.
        const double ticks = next ? std::min(valid_elapsed(elapsed), delay / 60.0) * 60.0 : 0.0;
        unsigned due = 0;
        size_t pending = 0;
        for (double age : ages) {
            age += ticks;
            if (age + epsilon >= delay)
                ++due;
            else
                ages[pending++] = age;
        }
        ages.resize(pending);
        // The elapsed interval ended before the native producer marked these hits.
        for (unsigned bit = 0; (incoming >> bit) != 0; ++bit)
            if (incoming & (1U << bit))
                ages.push_back(double(bit));

        // Keep native queue visibility and leave bit 0 free for the next writer,
        // including a second marked hit before the next 60 Hz tick.
        published = 0;
        for (double age : ages)
            published |= 1U << std::max(1U, static_cast<unsigned>(age + epsilon));
        mask = published;
        return due;
    }
};
} // namespace gd
