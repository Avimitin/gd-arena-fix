#pragma once
#include "timing_math.h"
#include <vector>

namespace gd {
class AutoplayClock {
    static constexpr unsigned delay = 15;
    static constexpr uint32_t queue_bits = (1U << delay) - 1;
    static constexpr double eps = 1e-9;
    std::vector<double> ages;
    uint32_t published = 0;
    uint64_t last_serial = 0;

  public:
    unsigned advance(uint32_t& mask, uint64_t serial, double elapsed) {
        mask &= queue_bits;
        const bool next = serial > last_serial && serial - last_serial == 1;
        (void)((serial < last_serial || (mask & published) != published) && (ages.clear(), published = 0, 1));
        last_serial = serial;
        const auto incoming = mask & ~published;
        const double ticks = next ? std::min(valid_elapsed(elapsed), delay / 60.0) * 60.0 : 0.0;
        unsigned due = 0;
        size_t pend = 0;
        for (double age : ages)
            (age += ticks) + eps >= delay ? (void)++due : (void)(ages[pend++] = age);
        ages.resize(pend);
        for (unsigned bit = 0; (incoming >> bit) != 0; ++bit)
            (void)((incoming & (1U << bit)) && (ages.push_back(double(bit)), 1));
        published = 0;
        for (double age : ages)
            published |= 1U << std::max(1U, unsigned(age + eps));
        return mask = published, due;
    }
};
} // namespace gd
