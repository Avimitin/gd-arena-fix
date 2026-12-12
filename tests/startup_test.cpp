#include "../src/startup.h"
#include "../src/startup_fonts.h"
#include <cstdio>
using namespace gd::startup;
#define CHECK(x)                                                                                                       \
    do {                                                                                                               \
        if (!(x)) {                                                                                                    \
            std::printf("failed line %d\n", __LINE__);                                                                 \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (false)

int main() {
    CHECK(!gd::Config{}.fast_startup);
    const auto group = [](std::string_view name) { return batch_group(3, 2, 0, name); };
    CHECK(batch_group(3, 0, 0, "COMMON_10") && batch_group(3, 0, 0, "MAJOREVENT_RESULT_LIVE10"));
    CHECK(batch_group(8, 4, 20, "JA_GAME_COMMON_LIVE10") && !batch_group(8, 4, 22, "JA_GAME_COMMON_LIVE10"));
    CHECK(!batch_group(3, 2, 0, "COMMON_10") && !batch_group(8, 4, 24, "IMG_JKB00"));
    CHECK(can_overlap(1, 4, 1, 3, false));
    CHECK(!can_overlap(1, 4, 1, 3, true) && !can_overlap(1, 4, 1, 2, false) && !can_overlap(2, 4, 1, 3, false));
    CHECK(session_age(0) == 1 && session_age(1.5) == 91 && session_age(2.9999) == 180);
    CHECK(session_age(3) == 181 && session_age(9) == 181);
    CHECK(machine_ready(3, 4) && machine_ready(4, 5) && machine_ready(5, 6));
    CHECK(!machine_ready(5, 5) && !machine_ready(2, 2) && !machine_ready(7, 8));
    CHECK(network_ready(2, 3) && network_ready(6, 7) && network_ready(7, 9) && network_ready(11, 19));
    CHECK(!network_ready(2, 2) && !network_ready(6, 6) && !network_ready(10, 10));
    CHECK(!network_ready(5, 6) && !network_ready(7, 12) && !network_ready(12, 19));
    CHECK(group("CREDIT") && group("IMG_JKB00") && group("IMG_JKB90"));
    CHECK(!group("CREDITS") && !group("IMG_JKB") && !group("IMG_JKB4X"));
    CHECK(!group("ICON_ITEM") && !group("IMG_JKB000"));

    int calls = 0, index = 0;
    double time = 0;
    auto run = [&](int advance, int finish, double cost, int stop) {
        calls = index = 0;
        time = 0;
        return batch(
            [&]() -> char {
                index += advance;
                time += cost;
                return ++calls == finish ? 1 : 0;
            },
            [&] { return index; }, [&] { return calls != stop; }, [&] { return time; });
    };
    CHECK(run(1, 100, 0, 0) == 0 && calls == 64);
    CHECK(run(1, 3, 0, 0) == 1 && calls == 3);
    CHECK(run(1, 1, 0, 0) == 1 && calls == 1);
    CHECK(run(1, 100, .002, 0) == 0 && calls == 2);
    CHECK(run(1, 100, .010, 0) == 0 && calls == 1);
    CHECK(run(1, 100, 0, 3) == 0 && calls == 3);
    CHECK(run(0, 100, 0, 0) == 0 && calls == 1);
    CHECK(run(2, 100, 0, 0) == 0 && calls == 1);
    // Submit, consume and register three groups without a presentation.
    QueueState state{0, 0, 0, 0, 1, 0, false};
    int groups = 0, reads = 0, waits = 0;
    auto inspect = [&] { return state; };
    auto submit = [&] {
        ++groups;
        if (state.group == 1) {
            ++state.tail;
            state.group = 2;
        } else {
            state.group = ++state.index == 3 ? 3 : 1;
        }
    };
    auto pause = [&] { ++waits; };
    auto now = [&] { return time; };
    pump(2, inspect, [&] { ++state.head; }, submit, pause, now);
    CHECK(groups == 6 && state.head == 3 && state.group == 3 && waits == 0);
    state = {0, 1, 3, 0, 2, 0, false};
    auto stall = [&] { ++reads; };
    pump(2, inspect, stall, submit, pause, now);
    CHECK(reads == 2 && waits == 1 && groups == 6);
    state.step = 4;
    pump(2, inspect, stall, submit, pause, now);
    CHECK(reads == 3 && waits == 1);
    auto progress = [&] {
        ++state.entry;
        time += .009;
    };
    pump(2, inspect, progress, submit, pause, now);
    CHECK(state.entry == 2);
    pump(1, inspect, progress, submit, pause, now);
    state.blocked = true;
    pump(2, inspect, progress, submit, pause, now);
    CHECK(state.entry == 2 && groups == 6);
    state.blocked = false;
    pump(0, inspect, [&] { ++state.head; }, submit, pause, now);
    CHECK(state.head == state.tail && groups == 6);
    constexpr auto file = "/dev/raw/testmode_check.bin";
    CHECK(retry_delay(3, 0x80070002, file) == 5);
    CHECK(retry_delay(4, 0x80070002, file) == 300);
    CHECK(retry_delay(3, 0x80070005, file) == 300);
    CHECK(retry_delay(3, 0x80070002, "/dev/raw/other.bin") == 300);
    Glyphs glyphs;
    Glyph glyph{42, 32, 8, {3, 2, {1, 2}, 4, 0}};
    uint8_t src[]{1, 2, 3, 0, 4, 5, 6, 0}, dst[8]{};
    CHECK(glyphs.put(glyph, src));
    CHECK(!glyphs.put(glyph, src));
    auto bytes = glyphs.bytes();
    Glyphs warm;
    CHECK(warm.decode({bytes.begin(), bytes.end()}));
    DWORD count = 0;
    GLYPHMETRICS metrics{};
    CHECK(warm.get({42, 32}, metrics, 0, nullptr, count) && count == 8 && metrics.gmBlackBoxX == 3);
    CHECK(!warm.get({41, 32}, metrics, 8, dst, count));
    CHECK(!warm.get({42, 32}, metrics, 4, dst, count));
    CHECK(warm.get({42, 32}, metrics, 8, dst, count) && !memcmp(dst, src, 8));
    CHECK(!warm.decode({bytes.begin(), bytes.end() - 1}));
    CHECK(!warm.decode({}));
    glyph.metrics.gmBlackBoxX = 99999;
    CHECK(!glyphs.put(glyph, src));
    return 0;
}
