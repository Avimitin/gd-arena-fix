#pragma once
#include "note_diagnostics.h"
#include <span>
#include <string_view>

namespace gd::startup {
inline bool batch_group(int ph, int st, int att, std::string_view n) {
    return (ph == 3 && st == 0) ? (n == "COMMON_10" || n == "MAJOREVENT_RESULT_LIVE10" || n == "MAJOREVENT_RESULT_10" ||
                                   n == "NAMECOLOR_10")
           : (ph == 3 && st == 2) ? (n == "CREDIT" || (n.size() == 9 && n.starts_with("IMG_JKB") && n[7] >= '0' &&
                                                       n[7] <= '9' && n[8] >= '0' && n[8] <= '9'))
                                  : (ph == 8 && st == 4 && att == 20 &&
                                     (n == "COMMON_SUB_10" || n == "JA_COMMON_10" || n == "JA_GAME_COMMON_LIVE10" ||
                                      n == "JA_GAME_GF_10" || n == "JA_GAME_DM_10"));
}
inline bool can_overlap(int m, int idx, int b, int a, bool lnk) {
    return m == 1 && idx == 4 && b == 1 && a == 3 && !lnk;
}
inline int session_age(double dt) {
    return dt >= 3.0 ? 181 : dt <= 0 ? 1 : 1 + int(dt * 60);
}
inline bool network_ready(int b, int a) {
    return (b == 0 && a == 1) || (b >= 2 && b <= 4 && a == b + 1) || (b == 6 && a == 7) || (b == 7 && a == 9) ||
           (b == 10 && a == 11) || (b == 11 && a == 19);
}
inline bool machine_ready(int b, int a) {
    return b >= 2 && b <= 6 && a == b + 1;
}
struct QueueState {
    int head, tail, step, entry, group, index;
    bool blocked;
    bool operator==(const QueueState&) const = default;
};
template <class Inspect, class Service, class Group, class Yield, class Clock>
void pump(int phase, Inspect inspect, Service service, Group group, Yield yield, Clock now) {
    if (phase != 0 && phase != 2)
        return;
    const double dl = now() + 0.016;
    bool waited = false;
    for (auto st = inspect(); !st.blocked && now() < dl;) {
        if (st.head == st.tail) {
            if (phase != 2 || (st.group != 1 && st.group != 2))
                return;
            group();
        } else
            service();
        auto nx = inspect();
        if (st == nx) {
            if (st.head == st.tail || st.step != 3 || waited || now() >= dl)
                return;
            yield(), waited = true;
        } else
            waited = false;
        st = nx;
    }
}
template <class Load, class Index, class Valid, class Clock>
char batch(Load load, Index index, Valid valid, Clock now) {
    const double dl = now() + 0.004;
    for (unsigned c = 1;; ++c) {
        const int bef = index();
        const char r = load();
        if (r || c == 64 || !valid() || index() != bef + 1 || now() >= dl)
            return r;
    }
}
inline unsigned retry_delay(int stg, uint32_t err, std::string_view p) {
    return stg == 3 && err == 0x80070002u && p == "/dev/raw/testmode_check.bin" ? 5 : 300;
}
struct Glyph {
    uint64_t font;
    uint32_t character, bytes;
    GLYPHMETRICS metrics;
};
struct GlyphKey {
    uint64_t font;
    uint32_t character;
    bool operator==(const GlyphKey&) const = default;
};
struct GlyphHash {
    size_t operator()(GlyphKey k) const noexcept {
        uint64_t h = k.font ^ (uint64_t(k.character) * 0x9e3779b97f4a7c15ULL);
        return h ^= h >> 33, h *= 0xff51afd7ed558ccdULL, size_t(h ^ (h >> 33));
    }
};
class Glyphs {
    std::vector<uint8_t> data;
    FlatMap<GlyphKey, size_t, GlyphHash> index;

  public:
    static constexpr size_t limit = 96 * 1024 * 1024;
    bool decode(std::vector<uint8_t> bytes);
    bool put(const Glyph& glyph, const void* pixels);
    bool get(GlyphKey key, GLYPHMETRICS& metrics, DWORD capacity, void* pixels, DWORD& result) const;
    std::span<const uint8_t> bytes() const {
        return data;
    }
};
bool configure(const target::Profile& profile, std::vector<DiagnosticHook>& hooks,
               std::vector<InlineHook>& inline_hooks, std::vector<const target::Patch*>& patches);
} // namespace gd::startup
