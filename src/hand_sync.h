#pragma once
#include "note_diagnostics.h"
#include <cstring>

namespace gd::hand_sync {
namespace layout = target::layout;

// The play loop supplies song time in 1/300 s, independent of display refresh.
constexpr unsigned ticks(unsigned ms) {
    return (3 * ms + 5) / 10;
}

using Judge = int64_t (*)(unsigned, uint8_t*, void*, int, uint8_t*, uint8_t*, uint8_t*, int, int, int, uint8_t, uint8_t,
                          uint8_t);
using Update = int64_t (*)(unsigned, int64_t, uint8_t, unsigned);
using ReadFrets = int (*)(unsigned);
inline Judge native_judge;
inline Update native_update;
inline ReadFrets read_frets;

struct Pick {
    unsigned player;
    uint8_t* state;
    void* score;
    int frets;
    std::array<uint8_t*, 3> notes;
    std::array<int, 3> diff;
    uint8_t sound, mode, any_fret;

    int64_t submit() const {
        return native_judge(player, state, score, frets, notes[0], notes[1], notes[2], diff[0], diff[1], diff[2], sound,
                            mode, any_fret);
    }
    bool matches(int mask, int held) const {
        return mask && any_fret ? held != 0 : mask == held;
    }
    unsigned candidates() const {
        if (!state || state[layout::guitar_auto_pick])
            return 0;
        unsigned eligible = 0;
        for (unsigned i = 0; i < notes.size(); ++i) {
            const auto* note = notes[i];
            if (!note || diff[i] <= -60 || diff[i] >= 60)
                continue;
            const int mask = note[layout::note_frets];
            // Leave native selection intact for a playable alternative or a leading open note.
            if (matches(mask, frets) || (!i && !mask))
                return 0;
            if (mask && !(note[layout::note_status] & 0xf))
                eligible |= 1u << i;
        }
        return eligible;
    }
};

struct Player {
    uintptr_t chart = 0;
    int64_t now = 0, picked = 0;
    Pick saved{};
    unsigned eligible = 0;

    void begin(int64_t time, uintptr_t current_chart) {
        // Discard stale pointers before either a replacement or a post-update retry.
        constexpr unsigned stale_margin = ticks(500);
        if (eligible && (chart != current_chart || time < now ||
                         uint64_t(time) - uint64_t(picked) > ticks(config.hand_sync_ms) + stale_margin))
            eligible = 0;
        now = time;
        chart = current_chart;
    }
    int64_t pick(const Pick& input) {
        const auto mask = input.candidates();
        if (!mask)
            return input.submit();
        if (eligible && config.hand_sync_replacement_miss)
            saved.submit();
        saved = input;
        picked = now;
        eligible = mask;
        return 0;
    }
    void finish(int held) {
        if (!eligible)
            return;
        const auto elapsed = unsigned(now - picked);
        if (elapsed > ticks(config.hand_sync_ms)) {
            eligible = 0;
            saved.submit();
            return;
        }
        for (unsigned i = 0; i < saved.notes.size(); ++i) {
            if (!(eligible & (1u << i)))
                continue;
            auto* note = saved.notes[i];
            if ((note[layout::note_status] & 0xf) || !saved.matches(note[layout::note_frets], held))
                continue;
            // Resubmit only the first surviving match. Native code still determines the grade.
            eligible = 0;
            saved.frets = held;
            saved.notes = {note, nullptr, nullptr};
            saved.diff = {saved.diff[i] - (config.hand_sync_judge_at_pick ? 0 : int(elapsed)), 0, 0};
            saved.submit();
            return;
        }
    }
};
inline std::array<Player, 2> players{};

inline int64_t judge(unsigned player, uint8_t* state, void* score, int frets, uint8_t* first, uint8_t* second,
                     uint8_t* third, int d0, int d1, int d2, uint8_t sound, uint8_t mode, uint8_t any_fret) {
    const Pick input{player, state, score, frets, {first, second, third}, {d0, d1, d2}, sound, mode, any_fret};
    if (player >= players.size() || !players[player].chart)
        return input.submit();
    return players[player].pick(input);
}

// Mirror the player's chart lookup at the start of the native play loop.
inline uintptr_t active_chart(unsigned player) {
    const auto& p = target::get();
    if (memory(p.judgment_instrument) != 1)
        return 0;
    const auto chart =
        memory<uintptr_t>(p.judgment_charts + layout::guitar_chart_first + player * layout::guitar_chart_stride);
    return chart ? chart : memory<uintptr_t>(p.judgment_charts + layout::chart_fallback);
}
inline int64_t update(unsigned player, int64_t time, uint8_t mode, unsigned lanes) {
    if (player >= players.size())
        return native_update(player, time, mode, lanes);
    auto& slot = players[player];
    slot.begin(time, active_chart(player));
    const auto result = native_update(player, time, mode, lanes);
    if (slot.eligible)
        slot.finish(read_frets(player));
    return result;
}

inline void configure(const target::Profile& p, std::vector<DiagnosticHook>& hooks) {
    const auto& reader = p.guitar_read_frets;
    if (std::memcmp(at(reader.address), reader.signature.storage.data(), reader.signature.length))
        throw std::runtime_error("Hand Sync: native fret reader signature mismatch");
    read_frets = reinterpret_cast<ReadFrets>(at(reader.address));
    hooks.push_back(
        bind_hook(p.guitar_play_update, reinterpret_cast<void*>(update), reinterpret_cast<void**>(&native_update)));
    hooks.push_back(
        bind_hook(p.guitar_pick_judge, reinterpret_cast<void*>(judge), reinterpret_cast<void**>(&native_judge)));
}
} // namespace gd::hand_sync
