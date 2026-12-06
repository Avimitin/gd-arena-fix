#include "../src/autoplay_clock.h"
#include <cstdio>
#include <stdexcept>

static void check(bool passed, const char* message) {
    if (!passed)
        throw std::runtime_error(message);
}

static void check_refresh(unsigned hz) {
    gd::AutoplayClock clock;
    uint32_t mask = 1;
    const double dt = 1.0 / hz;
    check(clock.advance(mask, 1, dt) == 0 && mask != 0, "mark hit");
    const unsigned frame_due = (hz + 3) / 4; // first frame at or after 250 ms
    for (unsigned i = 1; i <= frame_due; ++i) {
        const bool due = i == frame_due;
        check(clock.advance(mask, i + 1, dt) == unsigned(due), "15 authored ticks at selected refresh");
        check((mask == 0) == due, "native pending state");
        check(clock.advance(mask, i + 1, dt) == 0, "duplicate callback in one frame");
    }
}

static void check_close_hits() {
    gd::AutoplayClock first, second;
    uint32_t a = 1, b = 0;
    constexpr double dt = 1.0 / 240;
    for (unsigned frame = 1; frame <= 63; ++frame) {
        if (frame == 2)
            a |= 1;
        if (frame == 3)
            b |= 1;
        check(first.advance(a, frame, dt) == unsigned(frame == 61 || frame == 62),
              "two marks less than one authored tick apart have independent deadlines");
        check(second.advance(b, frame, dt) == unsigned(frame == 63), "independent second player");
    }
    check(!a && !b, "players' queues drained");
}

static void check_stall_and_copy() {
    gd::AutoplayClock clock;
    uint32_t mask = (1U << 14) | (1U << 12);
    check(clock.advance(mask, 17, 1) == 0, "import a running native queue");
    mask |= 1;
    check(clock.advance(mask, 18, 2) == 2, "all old marks due during stall");
    check(mask != 0 && !(mask & 1), "new mark after stall retains full delay");
    mask |= 1;
    check(clock.advance(mask, 18, 2) == 0, "second mark in same frame");
    check(clock.advance(mask, 19, 14.0 / 60) == 0, "neither fresh mark fires early");
    check(clock.advance(mask, 22, 1) == 0, "inactive frames freeze both private deadlines");
    check(clock.advance(mask, 23, 1.0 / 60) == 2 && !mask, "both simultaneous deadlines fire");
}

static void check_reset() {
    gd::AutoplayClock clock;
    uint32_t mask = 1;
    clock.advance(mask, 5, 0);
    clock.advance(mask, 6, 14.0 / 60);
    mask = 1; // native player was reset and marked a new hit
    check(clock.advance(mask, 7, 1) == 0, "discard stale deadline on player reset");
    mask = 0;
    check(clock.advance(mask, 8, 1) == 0 && !mask, "cleared native queue stays empty");
    mask = 1U << 14;
    clock.advance(mask, 9, 0);
    check(clock.advance(mask, 100, 1) == 0, "frame gap does not accumulate inactive time");
    check(clock.advance(mask, 1, 1) == 0, "new frame epoch");
    check(clock.advance(mask, 2, 1.0 / 60) == 1 && !mask, "resume from copied native progress");
}

int main() {
    for (unsigned hz : {60U, 95U, 120U, 144U, 240U, 360U})
        check_refresh(hz);
    check_close_hits();
    check_stall_and_copy();
    check_reset();
    std::puts("PASS: AUTOPLAY Wailing delay, player queues, elapsed stalls and resets");
}
