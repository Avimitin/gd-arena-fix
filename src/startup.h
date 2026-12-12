#pragma once
#include "note_diagnostics.h"
#include <string_view>

namespace gd::startup {
inline bool batch_group(int phase, int step, int attract, std::string_view name) {
    if (phase == 3 && step == 0)
        return name == "COMMON_10" || name == "MAJOREVENT_RESULT_LIVE10" || name == "MAJOREVENT_RESULT_10" ||
               name == "NAMECOLOR_10";
    if (phase == 3 && step == 2)
        return name == "CREDIT" || (name.size() == 9 && name.starts_with("IMG_JKB") && name[7] >= '0' &&
                                    name[7] <= '9' && name[8] >= '0' && name[8] <= '9');
    return phase == 8 && step == 4 && attract == 20 &&
           (name == "COMMON_SUB_10" || name == "JA_COMMON_10" || name == "JA_GAME_COMMON_LIVE10" ||
            name == "JA_GAME_GF_10");
}

inline bool can_overlap(int mode, int index, int before, int after, bool linked) {
    return mode == 1 && index == 4 && before == 1 && after == 3 && !linked;
}

// State 3 compares the age against 180 before incrementing. Derive it from
// monotonic time even at 60 Hz, where the scene timing hooks are inactive.
inline int session_age(double elapsed) {
    return elapsed >= 3.0 ? 181 : elapsed <= 0 ? 1 : 1 + int(elapsed * 60);
}

// Chain only known forward transitions. Stop after sending a request (6,
// 10), while waiting for the manager (2), and on all error/retry paths.
inline bool network_ready(int before, int after) {
    return (before == 0 && after == 1) || (before >= 2 && before <= 4 && after == before + 1) ||
           (before == 6 && after == 7) || (before == 7 && after == 9) || (before == 10 && after == 11) ||
           (before == 11 && after == 19);
}

inline bool machine_ready(int before, int after) {
    return before >= 2 && before <= 6 && after == before + 1;
}

struct QueueState {
    int head, tail, step, entry, group, index;
    bool blocked;
    bool operator==(const QueueState&) const = default;
};

// Only service the queue and its group controller. The enclosing update
// also advances movies, starts workers and changes scenes, once per frame.
template <class Inspect, class Service, class Group, class Yield, class Clock>
void pump(int phase, Inspect inspect, Service service, Group group, Yield yield, Clock now) {
    if (phase != 0 && phase != 2)
        return;
    const double deadline = now() + 0.016;
    bool waited = false;
    auto state = inspect();
    while (!state.blocked && now() < deadline) {
        if (state.head == state.tail) {
            if (phase != 2 || (state.group != 1 && state.group != 2))
                return;
            group();
        } else {
            service();
        }
        auto next = inspect();
        if (state == next) {
            // Step 3 is an asynchronous file read. Give the worker one
            // chance to finish a short read, then return to the main loop.
            if (state.head == state.tail || state.step != 3 || waited || now() >= deadline)
                return;
            yield();
            waited = true;
        } else {
            waited = false;
        }
        state = next;
    }
}

// Repeat the native operation only while it consumes exactly one entry.
// Always return the native result, including an incomplete or failed load.
template <class Load, class Index, class Valid, class Clock>
char batch(Load load, Index index, Valid valid, Clock now) {
    const double deadline = now() + 0.004;
    for (unsigned calls = 1;; ++calls) {
        const int before = index();
        const char result = load();
        if (result || calls == 64 || !valid() || index() != before + 1 || now() >= deadline)
            return result;
    }
}

inline unsigned retry_delay(int stage, uint32_t error, std::string_view path) {
    // The virtual filesystem reports file-not-found as a Windows HRESULT.
    return stage == 3 && error == 0x80070002u && path == "/dev/raw/testmode_check.bin" ? 5 : 300;
}

bool configure(const target::Profile& profile, std::vector<DiagnosticHook>& hooks,
               std::vector<InlineHook>& inline_hooks, std::vector<const target::Patch*>& patches);
} // namespace gd::startup
