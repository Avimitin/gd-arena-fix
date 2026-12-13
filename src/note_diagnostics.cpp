#include "note_diagnostics.h"
#include "frame_profile.h"
#include "note_clock.h"
#include "scene_timing.h"
#include <algorithm>
#include <cstring>
#include <intrin.h>

namespace gd {
// These three game functions use standard Win64 float argument slots.
// IDA's inferred double/int types are incorrect; verified against MOVSS
// loads at the call sites and original function bodies.
using Batch = int64_t(__fastcall*)(int, float, unsigned, int64_t, unsigned char);
using Position = int64_t(__fastcall*)(int, int, float, float, float, int, unsigned, unsigned char);
using Draw = int64_t(__fastcall*)(int, float, float, float, int, unsigned char, int, unsigned, unsigned char);
static Batch original_batch;
static Position original_position;
static Draw original_draw;
struct Stats {
    unsigned batches = 0, moving = 0, repeated = 0;
    unsigned upcoming = 0, opaque = 0, faded = 0, past = 0;
    unsigned minimum_alpha = 255, maximum_alpha = 0;
    float speed_low = 1000000, speed_high = 0, song_time = 0;
    unsigned fade1 = 0, fade2 = 0;
    unsigned visual_moving = 0, visual_repeated = 0, projections = 0, shifted = 0;
    double correction_low = 0, correction_high = 0;
    bool have_correction = false;
};
static Stats stats[2];
static float previous_time[2]{};
static bool have_time[2]{};
static float previous_visual[2]{};
struct VisualClock {
    NoteClock clock;
    unsigned mode = 0;
    unsigned char skin = 0;
    bool identified = false;
};
static thread_local VisualClock clocks[2];
struct BatchContext {
    bool active = false;
    int player = 0;
    unsigned mode = 0;
    unsigned char skin = 0;
    float correction = 0;
};
static thread_local BatchContext batch_context;
struct NoteContext {
    bool active = false;
    float until = 0, speed = 0, raw_until = 0;
};
static thread_local NoteContext context;
// Aggregate submissions within a native chart pass. No per-note events,
// logging, texture reads or GPU synchronization in the frame profiler.
struct AlphaRange {
    unsigned upcoming = 0, faded = 0, minimum = 255, maximum = 0, crossed = 0;

    void observe(unsigned alpha) {
        if ((context.raw_until >= 0) != (context.until >= 0))
            ++crossed;
        if (!(context.until >= 0))
            return;
        ++upcoming;
        faded += alpha < 255;
        minimum = std::min(minimum, alpha);
        maximum = std::max(maximum, alpha);
    }
    void flush(const char* name, double now) const {
        if (!upcoming && !crossed)
            return;
        const uint64_t counts = (uint64_t(faded) << 32) | upcoming;
        const uint64_t range = (uint64_t(crossed) << 16) | (maximum << 8) | (upcoming ? minimum : 0);
        profile::record(name, now, now, counts, range);
    }
};
struct Appearance {
    int player;
    AlphaRange standard{}, alternate{}, special0{}, special1{};
    unsigned low_speed = UINT_MAX, high_speed = 0;
    void observe(unsigned alpha, int hit, unsigned char family) {
        // Families 0 and 1 use their own textures. Only the regular
        // fret-head path uses hit to switch sprite banks.
        auto& range = family == 0 ? special0 : family == 1 ? special1 : hit ? alternate : standard;
        range.observe(alpha);
        if (context.until >= 0 && context.speed >= 0 && context.speed < 1e6f) {
            const auto speed = unsigned(context.speed * 1000.0 + .5);
            low_speed = std::min(low_speed, speed);
            high_speed = std::max(high_speed, speed);
        }
    }
    void flush() const {
        const bool upcoming = standard.upcoming || alternate.upcoming || special0.upcoming || special1.upcoming;
        if (!upcoming && !standard.crossed && !alternate.crossed && !special0.crossed && !special1.crossed)
            return;
        const auto now = seconds();
        standard.flush(player ? "Guitar P2 alpha" : "Guitar P1 alpha", now);
        alternate.flush(player ? "Guitar P2 alternate alpha" : "Guitar P1 alternate alpha", now);
        special0.flush(player ? "Guitar P2 family 0 alpha" : "Guitar P1 family 0 alpha", now);
        special1.flush(player ? "Guitar P2 family 1 alpha" : "Guitar P1 family 1 alpha", now);
        if (!upcoming)
            return;
        const auto& p = target::get();
        const auto* options = memory<const uint8_t*>(p.note_options);
        const auto machine = memory<uint32_t>(p.machine_class);
        uint64_t style = uint64_t(machine) << 32;
        if (options) {
            using namespace target::layout;
            style |= (1u << 24) | (unsigned(options[note_artwork + player * note_artwork_stride]) << 16) |
                     (unsigned(options[note_fade2 + player]) << 8) | options[note_fade1 + player];
        }
        profile::record(player ? "Guitar P2 style" : "Guitar P1 style", now, now, style,
                        (uint64_t(high_speed) << 32) | low_speed);
    }
};
static thread_local Appearance* appearance;
static thread_local NoteClock dm_note_clock;
// The game presents the previous image before sampling the new notes.
// At that point the frame-entry delta still describes the previous update.
static thread_local uint64_t note_present_serial = 0;
static thread_local double note_present_elapsed = 0;
void note_present_interval(double elapsed) {
    const auto& frame = scene_frame();
    note_present_serial = frame.active ? frame.serial : 0;
    note_present_elapsed = elapsed;
}
static double note_interval(const SceneFrame& frame) {
    return note_present_serial == frame.serial ? note_present_elapsed : frame.elapsed;
}
static void record_clock(const char* name, float raw, float visual) {
    if (!(raw >= 0 && visual >= 0 && raw < 1e9f && visual < 1e9f))
        return;
    const auto now = seconds();
    constexpr auto us = 1e6 / NoteClock::ticks_per_second;
    profile::record(name, now, now, uint64_t(raw * us + .5), uint64_t(visual * us + .5));
}
struct DMCadenceStats {
    uint64_t frame = 0;
    unsigned samples = 0, raw_changed = 0, raw_repeated = 0, visual_changed = 0, visual_repeated = 0;
    float previous_raw = 0, previous_visual = 0;
    unsigned long_steps = 0, short_steps = 0, late_frames = 0;
    double max_step_ms = 0;
    double correction_low = 0, correction_high = 0;
    bool have_frame = false, have_previous = false;
    bool have_correction = false;
};
static thread_local DMCadenceStats dm_cadence;
static bool gf_callers_valid = true;
void set_gf_projection_callers_valid(bool valid) {
    gf_callers_valid = valid;
}
bool gf_projection_callers_valid() {
    return gf_callers_valid;
}

static void dm_note_clock_read(InlineContext& c) {
    const auto& profile = target::get();
    const auto site = std::find_if(profile.dm_clock_reads.begin(), profile.dm_clock_reads.end(), [&](const auto& read) {
        return c.ip == reinterpret_cast<uintptr_t>(at(read.site.address)) + read.site.signature.length;
    });
    if (site == profile.dm_clock_reads.end())
        return;

    const auto& frame = scene_frame();
    const float raw = *static_cast<const float*>(at(profile.dm_clock_raw));
    float visual = raw;
    const bool frame_known = frame.active && frame.serial != 0;
    const bool smoothing = config.note_smoothing && config.refresh > 60 && frame_known;
    const double elapsed = note_interval(frame);
    if (smoothing && std::isfinite(raw) && raw >= 0)
        visual = static_cast<float>(dm_note_clock.advance(frame.serial, raw, elapsed));
    else
        dm_note_clock.reset();

    if ((config.diagnostics || smoothing) && frame_known && std::isfinite(raw) && std::isfinite(visual) &&
        (!dm_cadence.have_frame || dm_cadence.frame != frame.serial)) {
        if (dm_cadence.have_previous && dm_cadence.frame + 1 == frame.serial) {
            const double step = (double(visual) - dm_cadence.previous_visual) / NoteClock::ticks_per_second;
            if (step >= 0 && step < NoteClock::max_elapsed) {
                dm_cadence.long_steps += step * config.refresh > 1.5;
                dm_cadence.short_steps += step * config.refresh < 0.5;
                dm_cadence.max_step_ms = std::max(dm_cadence.max_step_ms, step * 1000);
            }
            dm_cadence.late_frames += elapsed * config.refresh > 1.5;
            if (raw == dm_cadence.previous_raw)
                ++dm_cadence.raw_repeated;
            else
                ++dm_cadence.raw_changed;
            if (visual == dm_cadence.previous_visual)
                ++dm_cadence.visual_repeated;
            else
                ++dm_cadence.visual_changed;
        }
        ++dm_cadence.samples;
        if (profile::recording())
            record_clock("Drum clock", raw, visual);
        const double correction = double(visual) - raw;
        if (!dm_cadence.have_correction) {
            dm_cadence.correction_low = dm_cadence.correction_high = correction;
            dm_cadence.have_correction = true;
        } else {
            dm_cadence.correction_low = std::min(dm_cadence.correction_low, correction);
            dm_cadence.correction_high = std::max(dm_cadence.correction_high, correction);
        }
        dm_cadence.frame = frame.serial;
        dm_cadence.previous_raw = raw;
        dm_cadence.previous_visual = visual;
        dm_cadence.have_frame = dm_cadence.have_previous = true;
    }

    auto* destination = c.ymm(site->destination);
    memcpy(destination, &visual, sizeof(visual));
    memset(destination + sizeof(visual), 0, 32 - sizeof(visual));
}

static int64_t __fastcall batch(int player, float time, unsigned mode, int64_t unused, unsigned char skin) {
    const auto saved_batch = batch_context;
    batch_context = {};
    if (unsigned(player) < 2) {
        float visual = time;
        auto& state = clocks[player];
        const auto& frame = scene_frame();
        if (config.note_smoothing && gf_callers_valid && config.refresh > 60 && frame.active && std::isfinite(time) &&
            time >= 0) {
            if (!state.identified || state.mode != mode || state.skin != skin)
                state.clock.reset();
            state.identified = true;
            state.mode = mode;
            state.skin = skin;
            const auto smoothed = state.clock.advance(frame.serial, time, note_interval(frame));
            const auto correction = static_cast<float>(smoothed - double(time));
            visual = time + correction;
            batch_context = {true, player, mode, skin, correction};
        } else {
            state.clock.reset();
            state.identified = false;
        }
        if (profile::recording() && frame.active && frame.serial && time >= 0 && visual >= 0) {
            // Repeated chart passes share one sample, independently for each player.
            static thread_local uint64_t sampled[2]{};
            if (sampled[player] != frame.serial) {
                sampled[player] = frame.serial;
                record_clock(player ? "Guitar P2 clock" : "Guitar P1 clock", time, visual);
                if (note_present_serial != frame.serial) {
                    const auto now = seconds();
                    profile::record(player ? "Guitar P2 frame entry" : "Guitar P1 frame entry", now, now);
                }
            }
        }
        if (config.diagnostics) {
            auto& s = stats[player];
            ++s.batches;
            if (have_time[player]) {
                if (time == previous_time[player])
                    ++s.repeated;
                else
                    ++s.moving;
                if (visual == previous_visual[player])
                    ++s.visual_repeated;
                else
                    ++s.visual_moving;
            }
            have_time[player] = true;
            previous_time[player] = s.song_time = time;
            previous_visual[player] = visual;
            if (!s.have_correction) {
                s.correction_low = s.correction_high = batch_context.correction;
                s.have_correction = true;
            } else {
                s.correction_low = std::min(s.correction_low, double(batch_context.correction));
                s.correction_high = std::max(s.correction_high, double(batch_context.correction));
            }
        }
    }
    // Leave traversal, hit state and the shared song clock on the native time.
    const auto outer = appearance;
    Appearance sample{player};
    appearance = config.profile_notes && unsigned(player) < 2 && profile::recording() ? &sample : nullptr;
    const auto result = original_batch(player, time, mode, unused, skin);
    if (appearance)
        sample.flush();
    appearance = outer;
    batch_context = saved_batch;
    return result;
}
__declspec(noinline) static int64_t __fastcall position(int player, int lane, float until, float tail, float speed,
                                                        int hit, unsigned mode, unsigned char skin) {
    const float raw_until = until;
    if (batch_context.active && batch_context.player == player && batch_context.mode == mode &&
        batch_context.skin == skin && std::isfinite(until) && std::isfinite(tail)) {
        const auto caller = _ReturnAddress();
        const auto& calls = target::get().note_position_returns;
        if (std::any_of(calls.begin(), calls.end(), [&](uintptr_t va) { return caller == at(va); })) {
            // Both endpoints are relative chart times. Shift them equally before
            // native projection/fades; keep pinned/equal ends and durations intact.
            until -= batch_context.correction;
            tail -= batch_context.correction;
            if (config.diagnostics) {
                auto& s = stats[player];
                ++s.projections;
                s.shifted += batch_context.correction != 0;
            }
        }
    }
    if (!config.diagnostics && !appearance)
        return original_position(player, lane, until, tail, speed, hit, mode, skin);
    const auto saved = context;
    context = {true, until, speed, raw_until};
    auto result = original_position(player, lane, until, tail, speed, hit, mode, skin);
    context = saved;
    return result;
}
static int64_t __fastcall draw(int player, float x, float y, float tail, int lane, unsigned char alpha, int hit,
                               unsigned mode, unsigned char skin) {
    // Match the renderer's outer Y culling. Restrict to ordinary note heads.
    const bool visible = context.active && unsigned(player) < 2 && lane >= 0 && lane <= 8 && y >= -100.0f &&
                         y <= 820.0f && (mode != 0 || y >= 300.0f);
    if (visible && appearance && appearance->player == player)
        appearance->observe(alpha, hit, skin);
    if (visible && config.diagnostics) {
        auto& s = stats[player];
        if (context.until >= 0) {
            ++s.upcoming;
            if (alpha == 255)
                ++s.opaque;
            else
                ++s.faded;
            s.minimum_alpha = std::min(s.minimum_alpha, unsigned(alpha));
            s.maximum_alpha = std::max(s.maximum_alpha, unsigned(alpha));
            s.speed_low = std::min(s.speed_low, context.speed);
            s.speed_high = std::max(s.speed_high, context.speed);
            const auto options = *static_cast<const uint8_t**>(at(target::get().note_options));
            if (options) {
                s.fade1 = options[target::layout::note_fade1 + player];
                s.fade2 = options[target::layout::note_fade2 + player];
            }
        } else
            ++s.past;
    }
    // Observation only: pass every argument, including alpha, through unchanged.
    return original_draw(player, x, y, tail, lane, alpha, hit, mode, skin);
}
std::vector<DiagnosticHook> note_diagnostic_hooks() {
    std::vector<DiagnosticHook> hooks;
    const bool observe = config.diagnostics || config.profile_notes;
    if ((config.note_smoothing && gf_callers_valid && config.refresh > 60) || observe) {
        hooks.push_back(bind_hook(target::get().note_batch, reinterpret_cast<void*>(batch),
                                  reinterpret_cast<void**>(&original_batch)));
        hooks.push_back(bind_hook(target::get().note_position, reinterpret_cast<void*>(position),
                                  reinterpret_cast<void**>(&original_position)));
    }
    if (observe)
        hooks.push_back(bind_hook(target::get().note_draw, reinterpret_cast<void*>(draw),
                                  reinterpret_cast<void**>(&original_draw)));
    return hooks;
}
std::vector<InlineHook> note_inline_hooks() {
    std::vector<InlineHook> hooks;
    if (config.refresh > 60 && (config.note_smoothing || config.diagnostics)) {
        for (const auto& read : target::get().dm_clock_reads)
            hooks.push_back({&read.site, dm_note_clock_read});
    }
    return hooks;
}
void report_note_diagnostics(double elapsed) {
    for (unsigned player = 0; config.diagnostics && player < 2; ++player) {
        const auto& s = stats[player];
        log("NOTE P%u: batches %.2f/s, changed/repeated song positions %u/%u, song %.3f; upcoming %u opaque %u faded "
            "%u alpha %u..%u; past %u; speed scalar %.3f..%.3f; fade flags %u/%u",
            player + 1, s.batches / elapsed, s.moving, s.repeated, s.song_time, s.upcoming, s.opaque, s.faded,
            s.upcoming ? s.minimum_alpha : 0, s.maximum_alpha, s.past, s.upcoming ? s.speed_low : 0, s.speed_high,
            s.fade1, s.fade2);
        if (config.note_smoothing && gf_callers_valid && config.refresh > 60)
            log("NOTE CLOCK P%u: raw changed/repeated %u/%u; visual changed/repeated %u/%u; correction %.3f..%.3f ms; "
                "chart projections %u, shifted %u (visual only)",
                player + 1, s.moving, s.repeated, s.visual_moving, s.visual_repeated, s.correction_low / 0.3,
                s.correction_high / 0.3, s.projections, s.shifted);
        stats[player] = {};
    }
    if (dm_cadence.samples)
        log("DM NOTE CLOCK: %u render frames (%.2f/s), raw changed/held %u/%u, visual changed/held %u/%u, "
            "correction %.3f..%.3f ms, visual steps short/long %u/%u, max %.3f ms, late frames %u",
            dm_cadence.samples, dm_cadence.samples / elapsed, dm_cadence.raw_changed, dm_cadence.raw_repeated,
            dm_cadence.visual_changed, dm_cadence.visual_repeated, dm_cadence.correction_low / 0.3,
            dm_cadence.correction_high / 0.3, dm_cadence.short_steps, dm_cadence.long_steps, dm_cadence.max_step_ms,
            dm_cadence.late_frames);
    dm_cadence.long_steps = dm_cadence.short_steps = dm_cadence.late_frames = 0;
    dm_cadence.max_step_ms = 0;
    dm_cadence.samples = dm_cadence.raw_changed = dm_cadence.raw_repeated = 0;
    dm_cadence.visual_changed = dm_cadence.visual_repeated = 0;
    dm_cadence.correction_low = dm_cadence.correction_high = 0;
    dm_cadence.have_correction = false;
}
} // namespace gd
