#pragma once
#include "timing_math.h"

namespace gd {
struct ElapsedNativeCounter {
    ElapsedCounter clock;
    uint32_t expected = 0, identity = 0;
    bool initialized = false;
    bool restarted(uint32_t v, uint32_t st, uint64_t s) const {
        return !initialized || expected != v || identity != st || clock.seen + 1 < s;
    }
    void reset(uint32_t v, uint32_t st, uint64_t s) {
        clock.reset(s), initialized = true, expected = v, identity = st;
    }
    uint32_t advance(uint32_t v, uint32_t st, uint64_t s, double dt) {
        (void)(restarted(v, st, s) && (reset(v, st, s), 1));
        return initialized = true, identity = st, clock.advance(s, dt, 60, false);
    }
    void finish(uint32_t v) {
        expected = v;
    }
};
struct SceneTimeline {
    struct Event {
        uint64_t epoch = 0, call = 0;
        bool fired = false, result = false;
    };
    ElapsedCounter clock;
    uint64_t epoch = 0, call = 0;
    uint32_t value = 0, state = 0, origin = 0, previous = 0;
    bool initialized = false, first = false;
    void seek(uint32_t age, uint32_t id, uint64_t s) {
        value = previous = origin = age, state = id, initialized = first = true, ++epoch, clock.reset(s);
    }
    uint32_t begin(uint32_t age, uint32_t id, uint64_t s, double dt) {
        ++call, first = false;
        (void)((!initialized || age != value || id != state || clock.seen + 1 < s) && (seek(age, id, s), 1));
        return previous = age,
               value = uint32_t(std::min<uint64_t>(UINT32_MAX, uint64_t(age) + clock.advance(s, dt, 60, false)));
    }
    void synchronize(uint32_t age, uint32_t id, uint64_t s) {
        (void)((age != value || id != state) && (seek(age, id, s), 1));
    }
    bool event(Event& g, uint32_t pt) const {
        (void)(g.epoch != epoch && (g = {epoch, 0, false, false}, 1));
        return g.call == call
                   ? g.result
                   : (g.call = call, g.fired |= (g.result = !g.fired && pt >= origin && pt <= value), g.result);
    }
    uint32_t steps_from(uint32_t start) const {
        const uint64_t b = std::max(first ? uint64_t(previous) : uint64_t(previous) + 1, uint64_t(start));
        return b <= value ? uint32_t(uint64_t(value) - b + 1) : 0;
    }
    uint32_t periods(uint32_t start, uint32_t per) const {
        const uint64_t b = std::max(first ? uint64_t(previous) : uint64_t(previous) + 1, uint64_t(start));
        return (!per || b > value)
                   ? 0
                   : uint32_t((uint64_t(value) - start) / per + 1 - (b > start ? (b - 1 - start) / per + 1 : 0));
    }
};
} // namespace gd
