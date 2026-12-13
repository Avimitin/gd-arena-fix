#pragma once
#include "mod.h"
#include <atomic>

namespace gd::profile {
// A single bounded capture per launch, armed by an empty marker next to the INI.
enum class Mode { Off, Armed, Recording };
inline std::atomic<Mode> mode{Mode::Off};
bool requested(const wchar_t* ini) noexcept;
void arm(const wchar_t* ini, unsigned duration_ms = 20000) noexcept;
void gameplay();
void record(const char* name, double begin, double end, uint64_t a = 0, uint64_t b = 0);
void presented(double done);
inline bool recording() {
    return mode.load(std::memory_order_relaxed) == Mode::Recording;
}
inline double start() {
    return recording() ? seconds() : 0;
}
struct Scope {
    const char* name;
    double begin = start();
    ~Scope() {
        if (begin)
            record(name, begin, seconds());
    }
};
} // namespace gd::profile
