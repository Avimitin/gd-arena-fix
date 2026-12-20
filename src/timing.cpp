#include "mod.h"
#include "animations.h"
#include "autoplay.h"
#include "autoplay_clock.h"
#include "backgrounds.h"
#include "characters.h"
#include "frame_profile.h"
#include "guitar_two_player.h"
#include "hand_sync.h"
#include "live2d.h"
#include "navigation.h"
#include "note_clock.h"
#include "note_diagnostics.h"
#include "notes.h"
#include "routing.h"
#include "scene_timing.h"
#include "shutters.h"
#include "startup.h"
#include "timing_math.h"
#include "../third_party/minhook/include/MinHook.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <intrin.h>
#include <limits>
#include <stdexcept>

#define WHEN(c, ...) ((void)((c) && ((__VA_ARGS__), 1)))
#define FN(sig, ...)                                                                                                   \
    sig {                                                                                                              \
        __VA_ARGS__;                                                                                                   \
    }
#define HK(name, sig, ...) constexpr auto name = +[] sig { __VA_ARGS__; }

namespace gd {
namespace note_ns {
int64_t(__fastcall* original_batch)(int, float, unsigned, int64_t, unsigned char);
int64_t(__fastcall* original_position)(int, int, float, float, float, int, unsigned, unsigned char);
int64_t(__fastcall* original_draw)(int, float, float, float, int, unsigned char, int, unsigned, unsigned char);
struct Stats {
    unsigned batches = 0, moving = 0, repeated = 0, upcoming = 0, opaque = 0, faded = 0, past = 0, min_alpha = 255,
             max_alpha = 0, fade1 = 0, fade2 = 0, visual_moving = 0, visual_repeated = 0, projections = 0, shifted = 0;
    float speed_low = 1e6f, speed_high = 0, song_time = 0;
    double corr_low = 0, corr_high = 0;
    bool have_corr = false;
} stats[2];
float prev_time[2]{}, prev_visual[2]{};
bool have_time[2]{}, gf_callers_valid = true;
struct {
    NoteClock clock;
    unsigned mode = 0;
    unsigned char skin = 0;
    bool identified = false;
} thread_local clocks[2];
struct {
    bool active = false;
    int player = 0;
    unsigned mode = 0;
    unsigned char skin = 0;
    float correction = 0;
} thread_local batch_ctx;
struct {
    bool active = false;
    float until = 0, speed = 0, raw_until = 0;
} thread_local note_ctx;

struct AlphaRange {
    unsigned upcoming = 0, faded = 0, min_a = 255, max_a = 0, crossed = 0;
    FN(void observe(unsigned a), crossed += (note_ctx.raw_until >= 0) != (note_ctx.until >= 0);
       WHEN(note_ctx.until >= 0,
            (++upcoming, faded += a < 255, min_a = std::min(min_a, a), max_a = std::max(max_a, a))))
    FN(void flush(const char* nm, double now) const,
       WHEN(upcoming || crossed, profile::record(nm, now, now, (uint64_t(faded) << 32) | upcoming,
                                                 (uint64_t(crossed) << 16) | (max_a << 8) | (upcoming ? min_a : 0))))
};
struct Appearance {
    int player;
    AlphaRange std_r{}, alt_r{}, sp0{}, sp1{};
    unsigned lo_spd = UINT_MAX, hi_spd = 0;
    FN(void observe(unsigned a, int hit, unsigned char fam), (fam == 0   ? sp0
                                                              : fam == 1 ? sp1
                                                              : hit      ? alt_r
                                                                         : std_r)
                                                                 .observe(a);
       const auto s = unsigned(note_ctx.speed * 1000.0 + .5);
       WHEN(note_ctx.until >= 0 && note_ctx.speed >= 0 && note_ctx.speed < 1e6f,
            (lo_spd = std::min(lo_spd, s), hi_spd = std::max(hi_spd, s))))
    FN(
        void flush() const, const bool up = std_r.upcoming || alt_r.upcoming || sp0.upcoming || sp1.upcoming;
        if (!up && !std_r.crossed && !alt_r.crossed && !sp0.crossed && !sp1.crossed) return; const auto now = seconds();
        std_r.flush(player ? "Guitar P2 alpha" : "Guitar P1 alpha", now);
        alt_r.flush(player ? "Guitar P2 alternate alpha" : "Guitar P1 alternate alpha", now);
        sp0.flush(player ? "Guitar P2 family 0 alpha" : "Guitar P1 family 0 alpha", now);
        sp1.flush(player ? "Guitar P2 family 1 alpha" : "Guitar P1 family 1 alpha", now); if (!up) return;
        const auto& p = target::get(); uint64_t st = uint64_t(memory<uint32_t>(p.machine_class)) << 32;
        if (const auto* opt = memory<const uint8_t*>(p.note_options)) {
            using namespace target::layout;
            st |= (1u << 24) | (unsigned(opt[note_artwork + player * note_artwork_stride]) << 16) |
                  (unsigned(opt[note_fade2 + player]) << 8) | opt[note_fade1 + player];
        } profile::record(player ? "Guitar P2 style" : "Guitar P1 style", now, now, st,
                          (uint64_t(hi_spd) << 32) | lo_spd))
};
thread_local Appearance* appearance;
thread_local NoteClock dm_note_clock;
thread_local uint64_t present_serial = 0;
thread_local double present_elapsed = 0;
FN(double interval(const SceneFrame& f), return present_serial == f.serial ? present_elapsed : f.elapsed)
FN(void record_clock(const char* nm, float raw, float vis), const auto now = seconds(),
   us = 1e6 / NoteClock::ticks_per_second;
   WHEN(raw >= 0 && vis >= 0 && raw < 1e9f && vis < 1e9f,
        profile::record(nm, now, now, uint64_t(raw* us + .5), uint64_t(vis* us + .5))))
struct {
    uint64_t frame = 0;
    unsigned samples = 0, raw_chg = 0, raw_rep = 0, vis_chg = 0, vis_rep = 0, long_st = 0, short_st = 0, late_fr = 0;
    float prev_raw = 0, prev_vis = 0;
    double max_ms = 0, corr_lo = 0, corr_hi = 0;
    bool have_fr = false, have_prev = false, have_corr = false;
} thread_local dm_cad;

HK(
    dm_note_clock_read, (InlineContext & c), const auto& p = target::get();
    const size_t idx = resolve_site(c, p.dm_clock_reads); if (idx >= p.dm_clock_reads.size()) return;
    const auto& f = scene_frame(); const float raw = *static_cast<const float*>(at(p.dm_clock_raw));
    const bool kn = f.active && f.serial != 0, sm = config.note_smoothing && config.refresh > 60 && kn;
    const double dt = interval(f);
    const float vis = (sm && std::isfinite(raw) && raw >= 0) ? float(dm_note_clock.advance(f.serial, raw, dt))
                                                             : (dm_note_clock.reset(), raw);
    if ((config.diagnostics || sm) && kn && std::isfinite(raw) && std::isfinite(vis) &&
        (!dm_cad.have_fr || dm_cad.frame != f.serial)) {
        if (dm_cad.have_prev && dm_cad.frame + 1 == f.serial) {
            const double stp = (double(vis) - dm_cad.prev_vis) / NoteClock::ticks_per_second;
            WHEN(stp >= 0 && stp < NoteClock::max_elapsed,
                 (dm_cad.long_st += stp * config.refresh > 1.5, dm_cad.short_st += stp * config.refresh < 0.5,
                  dm_cad.max_ms = std::max(dm_cad.max_ms, stp * 1000)));
            dm_cad.late_fr += dt * config.refresh > 1.5;
            ++(raw == dm_cad.prev_raw ? dm_cad.raw_rep : dm_cad.raw_chg),
                ++(vis == dm_cad.prev_vis ? dm_cad.vis_rep : dm_cad.vis_chg);
        }
        ++dm_cad.samples, WHEN(profile::recording(), record_clock("Drum clock", raw, vis));
        const double corr = double(vis) - raw;
        dm_cad.corr_lo = dm_cad.have_corr ? std::min(dm_cad.corr_lo, corr) : corr,
        dm_cad.corr_hi = dm_cad.have_corr ? std::max(dm_cad.corr_hi, corr) : corr;
        dm_cad.have_corr = dm_cad.have_fr = dm_cad.have_prev = true, dm_cad.frame = f.serial, dm_cad.prev_raw = raw,
        dm_cad.prev_vis = vis;
    } auto* dst = c.ymm(p.dm_clock_reads[idx].destination);
    memcpy(dst, &vis, 4); memset(dst + 4, 0, 28));
HK(
    batch, (int pl, float time, unsigned mode, int64_t unused, unsigned char skin)->int64_t,
    const auto saved = batch_ctx;
    batch_ctx = {}; if (unsigned(pl) < 2) {
        float vis = time;
        auto& st = clocks[pl];
        const auto& f = scene_frame();
        if (config.note_smoothing && gf_callers_valid && config.refresh > 60 && f.active && std::isfinite(time) &&
            time >= 0) {
            WHEN(!st.identified || st.mode != mode || st.skin != skin, st.clock.reset());
            st.identified = true, st.mode = mode, st.skin = skin;
            const auto corr = float(st.clock.advance(f.serial, time, interval(f)) - double(time));
            vis = time + corr, batch_ctx = {true, pl, mode, skin, corr};
        } else
            st.clock.reset(), st.identified = false;
        if (profile::recording() && f.active && f.serial && time >= 0 && vis >= 0) {
            static thread_local uint64_t sampled[2]{};
            const auto now = seconds();
            WHEN(sampled[pl] != f.serial,
                 (sampled[pl] = f.serial, record_clock(pl ? "Guitar P2 clock" : "Guitar P1 clock", time, vis),
                  WHEN(present_serial != f.serial,
                       profile::record(pl ? "Guitar P2 frame entry" : "Guitar P1 frame entry", now, now))));
        }
        if (config.diagnostics) {
            auto& s = stats[pl];
            ++s.batches;
            WHEN(have_time[pl], (++(time == prev_time[pl] ? s.repeated : s.moving),
                                 ++(vis == prev_visual[pl] ? s.visual_repeated : s.visual_moving)));
            have_time[pl] = true, prev_time[pl] = s.song_time = time, prev_visual[pl] = vis;
            s.corr_low = s.have_corr ? std::min(s.corr_low, double(batch_ctx.correction)) : batch_ctx.correction;
            s.corr_high = s.have_corr ? std::max(s.corr_high, double(batch_ctx.correction)) : batch_ctx.correction;
            s.have_corr = true;
        }
    } const auto outer = appearance;
    Appearance smp{pl}; appearance = config.profile_notes && unsigned(pl) < 2 && profile::recording() ? &smp : nullptr;
    const auto res = original_batch(pl, time, mode, unused, skin); WHEN(appearance, smp.flush()); appearance = outer;
    batch_ctx = saved; return res);
__declspec(noinline) int64_t __fastcall position(int pl, int lane, float until, float tail, float spd, int hit,
                                                 unsigned mode, unsigned char skin) {
    const float raw_until = until;
    if (batch_ctx.active && batch_ctx.player == pl && batch_ctx.mode == mode && batch_ctx.skin == skin &&
        std::isfinite(until) && std::isfinite(tail)) {
        const auto caller = _ReturnAddress();
        const auto& calls = target::get().note_position_returns;
        WHEN(std::any_of(calls.begin(), calls.end(), [&](uintptr_t va) { return caller == at(va); }),
             (until -= batch_ctx.correction, tail -= batch_ctx.correction,
              WHEN(config.diagnostics, (++stats[pl].projections, stats[pl].shifted += batch_ctx.correction != 0))));
    }
    if (!config.diagnostics && !appearance)
        return original_position(pl, lane, until, tail, spd, hit, mode, skin);
    const auto saved = std::exchange(note_ctx, {true, until, spd, raw_until});
    const auto res = original_position(pl, lane, until, tail, spd, hit, mode, skin);
    return note_ctx = saved, res;
}
HK(
    draw,
    (int pl, float x, float y, float tail, int lane, unsigned char alpha, int hit, unsigned mode, unsigned char skin)
        ->int64_t,
    const bool vis = note_ctx.active && unsigned(pl) < 2 && lane >= 0 && lane <= 8 && y >= -100.f && y <= 820.f &&
                     (mode != 0 || y >= 300.f);
    WHEN(vis && appearance && appearance->player == pl, appearance->observe(alpha, hit, skin));
    if (vis && config.diagnostics) {
        auto& s = stats[pl];
        if (note_ctx.until >= 0) {
            ++s.upcoming, ++(alpha == 255 ? s.opaque : s.faded);
            s.min_alpha = std::min(s.min_alpha, unsigned(alpha)), s.max_alpha = std::max(s.max_alpha, unsigned(alpha));
            s.speed_low = std::min(s.speed_low, note_ctx.speed), s.speed_high = std::max(s.speed_high, note_ctx.speed);
            const auto* opt = *static_cast<const uint8_t**>(at(target::get().note_options));
            WHEN(opt, (s.fade1 = opt[target::layout::note_fade1 + pl], s.fade2 = opt[target::layout::note_fade2 + pl]));
        } else
            ++s.past;
    } notes::GuitarNoteScope note_scope(pl, lane);
    return original_draw(pl, x, y, tail, lane, alpha, hit, mode, skin));
} // namespace note_ns

FN(void note_present_interval(double dt), const auto& f = scene_frame();
   note_ns::present_serial = f.active ? f.serial : 0; note_ns::present_elapsed = dt)
FN(void set_gf_projection_callers_valid(bool v), note_ns::gf_callers_valid = v)
FN(bool gf_projection_callers_valid(), return note_ns::gf_callers_valid)
FN(
    std::vector<DiagnosticHook> note_diagnostic_hooks(), std::vector<DiagnosticHook> h;
    const bool obs = config.diagnostics || config.profile_notes;
    auto hk =
        [&](const target::Site& s, auto* fn, auto** orig) {
            h.push_back(bind_hook(s, reinterpret_cast<void*>(fn), reinterpret_cast<void**>(orig)));
        };
    WHEN((config.note_smoothing && note_ns::gf_callers_valid && config.refresh > 60) || obs,
         (hk(target::get().note_batch, note_ns::batch, &note_ns::original_batch),
          hk(target::get().note_position, note_ns::position, &note_ns::original_position)));
    WHEN(obs || config.notes.guitar_enabled(), hk(target::get().note_draw, note_ns::draw, &note_ns::original_draw));
    return h)
FN(std::vector<InlineHook> note_inline_hooks(), std::vector<InlineHook> h;
   WHEN(config.refresh > 60 && (config.note_smoothing || config.diagnostics),
        bind_sites(h, target::get().dm_clock_reads, note_ns::dm_note_clock_read));
   return h)
FN(
    void report_note_diagnostics(double dt), using namespace note_ns;
    for (unsigned pl = 0; config.diagnostics && pl < 2; ++pl) {
        const auto& s = stats[pl];
        log("NOTE P%u: batches %.2f/s, changed/repeated song positions %u/%u, song %.3f; upcoming %u opaque %u faded "
            "%u alpha %u..%u; past %u; speed scalar %.3f..%.3f; fade flags %u/%u",
            pl + 1, s.batches / dt, s.moving, s.repeated, s.song_time, s.upcoming, s.opaque, s.faded,
            s.upcoming ? s.min_alpha : 0, s.max_alpha, s.past, s.upcoming ? s.speed_low : 0, s.speed_high, s.fade1,
            s.fade2);
        WHEN(config.note_smoothing && gf_callers_valid && config.refresh > 60,
             log("NOTE CLOCK P%u: raw changed/repeated %u/%u; visual changed/repeated %u/%u; correction %.3f..%.3f ms; "
                 "chart projections %u, shifted %u (visual only)",
                 pl + 1, s.moving, s.repeated, s.visual_moving, s.visual_repeated, s.corr_low / 0.3, s.corr_high / 0.3,
                 s.projections, s.shifted));
        stats[pl] = {};
    } WHEN(dm_cad.samples, log("DM NOTE CLOCK: %u render frames (%.2f/s), raw changed/held %u/%u, visual changed/held "
                               "%u/%u, correction "
                               "%.3f..%.3f ms, visual steps short/long %u/%u, max %.3f ms, late frames %u",
                               dm_cad.samples, dm_cad.samples / dt, dm_cad.raw_chg, dm_cad.raw_rep, dm_cad.vis_chg,
                               dm_cad.vis_rep, dm_cad.corr_lo / 0.3, dm_cad.corr_hi / 0.3, dm_cad.short_st,
                               dm_cad.long_st, dm_cad.max_ms, dm_cad.late_fr));
    dm_cad.long_st = dm_cad.short_st = dm_cad.late_fr = dm_cad.samples = dm_cad.raw_chg = dm_cad.raw_rep =
        dm_cad.vis_chg = dm_cad.vis_rep = 0;
    dm_cad.max_ms = dm_cad.corr_lo = dm_cad.corr_hi = 0; dm_cad.have_corr = false)

namespace selection_diag {
namespace L = target::layout::selection;
int64_t(__fastcall* original_request)(int, int);
int64_t(__fastcall* original_update)(int64_t, uint64_t, uint64_t);
template <class T>
FN(T sf(const void* o, size_t off), return *reinterpret_cast<const T*>(static_cast<const uint8_t*>(o) + off))
struct Snapshot {
    void *owner = nullptr, *ui = nullptr;
    int stage = 0, enabled = 0, input = 0, lock1 = 0, lock2 = 0, direction = 0, phase = 0, velocity = 0, idle = 0;
    unsigned skip1 = 0, skip2 = 0, valid = 0, ready = 0, continuation = 0;
};
FN(
    Snapshot snapshot(), Snapshot s;
    if ((s.owner = *static_cast<void**>(at(target::get().selection_owner))) != nullptr) {
        s.stage = sf<int>(s.owner, L::stage), s.enabled = sf<int>(s.owner, L::enabled),
        s.input = sf<int>(s.owner, L::input_mode), s.lock1 = sf<int>(s.owner, L::lock1),
        s.lock2 = sf<int>(s.owner, L::lock2), s.skip1 = sf<uint8_t>(s.owner, L::skip1),
        s.skip2 = sf<uint8_t>(s.owner, L::skip2);
        WHEN((s.ui = sf<void*>(s.owner, L::main_ui)) != nullptr,
             (s.valid = sf<uint8_t>(s.ui, L::valid), s.ready = sf<uint8_t>(s.ui, L::ready),
              s.continuation = sf<uint8_t>(s.ui, L::continuation), s.direction = sf<int>(s.ui, L::direction),
              s.phase = sf<int>(s.ui, L::phase), s.velocity = sf<int>(s.ui, L::velocity),
              s.idle = sf<int>(s.ui, L::idle)));
    } return s)
struct {
    unsigned req = 0, acc = 0, rej[7]{}, upd = 0, prog = 0, comp = 0;
    int last_dir = 0;
} thread_local sel;
thread_local double last_rep = 0, last_req = -100;
FN(
    void report(const Snapshot& s), const double now = seconds(); if (now - last_rep < 1 || now - last_req > 10) return;
    int frm = -1, val = 0; if (s.ui && s.valid) {
        auto* clip = static_cast<uint8_t*>(s.ui) + L::clip;
        auto** tbl = *reinterpret_cast<void***>(clip);
        WHEN(tbl && reinterpret_cast<uint8_t(__fastcall*)(void*)>(tbl[L::clip_valid_slot])(clip) &&
                 reinterpret_cast<uint8_t(__fastcall*)(void*, int*)>(tbl[L::clip_frame_slot])(clip, &val),
             frm = val);
    } auto* pend = static_cast<const int*>(at(target::get().selection_pending));
    log("SELECT dt=%.3f req=%u accepted=%u reject(lock1/null/lock2/invalid/phase/busy/other)=%u/%u/%u/%u/%u/%u/%u "
        "last=%d updates=%u progress=%u completed=%u; owner=%p ui=%p stage=%d enabled=%d input=%d locks=%d/%d "
        "skip=%u/%u valid=%u ready=%u dir=%d continue=%u phase=%d velocity=%d idle=%d afp=%d song=%d pending=%d/%d",
        now - last_rep, sel.req, sel.acc, sel.rej[0], sel.rej[1], sel.rej[2], sel.rej[3], sel.rej[4], sel.rej[5],
        sel.rej[6], sel.last_dir, sel.upd, sel.prog, sel.comp, s.owner, s.ui, s.stage, s.enabled, s.input, s.lock1,
        s.lock2, s.skip1, s.skip2, s.valid, s.ready, s.direction, s.continuation, s.phase, s.velocity, s.idle, frm,
        *static_cast<const int*>(at(target::get().selection_index)), pend[0], pend[1]);
    sel = {}; last_rep = now)
HK(request, (int dir, int snd)->int64_t, const auto b = snapshot(); const auto r = original_request(dir, snd);
   WHEN(dir, (++sel.req, sel.last_dir = dir, last_req = seconds(),
              r ? ++sel.acc
                : ++sel.rej[b.lock1          ? 0
                            : !b.ui          ? 1
                            : b.lock2        ? 2
                            : !b.valid       ? 3
                            : b.phase >= 500 ? 4
                            : b.direction    ? 5
                                             : 6],
              report(snapshot())));
   return r);
HK(update, (int64_t a, uint64_t b, uint64_t c)->int64_t, const auto bef = snapshot();
   const auto r = original_update(a, b, c); const auto aft = snapshot(); ++sel.upd;
   WHEN(bef.ui && bef.ui == aft.ui, (sel.prog += bef.phase != aft.phase, sel.comp += bef.direction && !aft.direction));
   report(aft); return r);
} // namespace selection_diag

FN(std::vector<DiagnosticHook> selection_diagnostic_hooks(),
   return {bind_hook(target::get().selection_request, reinterpret_cast<void*>(selection_diag::request),
                     reinterpret_cast<void**>(&selection_diag::original_request)),
           bind_hook(target::get().selection_update, reinterpret_cast<void*>(selection_diag::update),
                     reinterpret_cast<void**>(&selection_diag::original_update))})

namespace {
constexpr size_t test_queue = 7, save_shifted_queue = 13;
FN(bool match_bytes(uintptr_t va, const auto& b), return !memcmp(at(va), b.storage.data(), b.length))
HK(
    autoplay_feedback, (InlineContext & c), const auto& p = target::get();
    const auto blk = reinterpret_cast<uintptr_t>(at(p.autoplay_patches[target::autoplay_feedback_index].address));
    auto& mask = *reinterpret_cast<uint32_t*>(c.r14 + target::layout::judgment_feedback);
    const auto& frm = scene_frame(); static thread_local FlatMap<uintptr_t, AutoplayClock> clocks;
    const bool silent_preview = p.options_preview_silent && p.options_preview_check &&
                                *static_cast<const uint8_t*>(at(p.options_preview_silent)) != 0 &&
                                *static_cast<const uint8_t*>(at(p.options_preview_check)) == 0;
    if (silent_preview) {
        mask = 0;
        *reinterpret_cast<uint8_t*>(c.r14 + target::layout::judgment_feedback_active) = 0;
        return clocks.erase(c.r14), c.rax = 0, (void)(c.ip = blk + test_queue);
    } if (!frm.active || !mask) return clocks.erase(c.r14),
    c.rax = mask, (void)(c.ip = blk + test_queue);
    const unsigned due = clocks[c.r14].advance(mask, frm.serial, frm.elapsed);
    WHEN(due > 1, *reinterpret_cast<uint8_t*>(c.r14 + target::layout::judgment_feedback_active) = mask != 0);
    for (unsigned i = 1; i < due;
         ++i) reinterpret_cast<void(__fastcall*)(uint32_t)>(at(p.autoplay_wail))(uint32_t(c.rbx));
    c.rax = mask | (due ? 1U << 15 : 0U); c.ip = blk + save_shifted_queue);
} // namespace

FN(
    AutoplayMode detect_autoplay(bool req), const auto& pts = target::get().autoplay_patches;
    const bool ext = std::any_of(pts.begin(), pts.end(),
                                 [](const auto& p) { return p.after.length >= 7 && match_bytes(p.address, p.after); });
    if (!req && !ext) return AutoplayMode::Off;
    for (const auto& p : pts) if (!match_bytes(p.address, ext ? p.after : p.before)) {
        char msg[144];
        snprintf(msg, sizeof(msg), "incomplete or conflicting AUTOPLAY patch at %llX. No patches installed",
                 static_cast<unsigned long long>(p.address));
        throw std::runtime_error(msg);
    } return ext
        ? AutoplayMode::External
        : AutoplayMode::BuiltIn)
FN(InlineBridge prepare_autoplay_feedback(AutoplayMode mode),
   const auto& p = target::get().autoplay_patches[target::autoplay_feedback_index];
   const auto& bef = mode == AutoplayMode::BuiltIn ? p.before : p.after; target::Site entry{p.address, {}};
   entry.signature.length = mode == AutoplayMode::BuiltIn ? 6 : test_queue;
   std::copy_n(bef.storage.data(), entry.signature.length, entry.signature.storage.data());
   WHEN(!match_bytes(p.address, bef), throw std::runtime_error("AUTOPLAY Wailing block changed during initialization"));
   auto br = prepare_inline_hook({&entry, autoplay_feedback}); auto repl = p.after.copy();
   std::copy_n(br.replacement.begin(), 5, repl.begin()); br.replacement = std::move(repl); return br)

static int64_t(__fastcall* original_present)();
static int64_t(__fastcall* original_frame)(int64_t, int64_t, void*);
static int64_t(__fastcall* original_audio)(unsigned, int);
static int64_t(__fastcall* original_filter)(unsigned char);
static int64_t(__fastcall* original_afp)(float, int, unsigned);
static std::vector<ExtraHook> pending_transaction_hooks;
FN(void set_transaction_hooks(std::vector<ExtraHook> hooks), pending_transaction_hooks = std::move(hooks))

static thread_local FractionalTicks audio_fraction, filter_fraction;
static thread_local uint64_t audio_fallback_frame = 0, filter_fallback_frame = 0;
struct PlaybackSample {
    uint64_t frame = 0;
    uint32_t integer = 0;
    double ticks = 0;
    bool valid = false;
};
static thread_local PlaybackSample samples[2];
struct Capture {
    bool called = false;
    int32_t position = 0;
};
static thread_local Capture* pending_capture;

FN(static bool valid_note_projection_callers(const target::Profile& p),
   return std::all_of(p.note_position_returns.begin(), p.note_position_returns.end(), [&](uintptr_t va) {
       const auto* ins = va >= 5 ? static_cast<const uint8_t*>(at(va)) - 5 : nullptr;
       int32_t rel = 0;
       return ins && (memcpy(&rel, ins + 1, 4), ins[0] == 0xe8 && ins + 5 + rel == at(p.note_position.address));
   }))
FN(static bool valid_dm_clock_reads(const target::Profile& p),
   return std::all_of(p.dm_clock_reads.begin(), p.dm_clock_reads.end(), [&](const auto& rd) {
       const auto* ins = rd.site.signature.length == 8 ? static_cast<const uint8_t*>(at(rd.site.address)) : nullptr;
       int32_t rel = 0;
       return ins && (memcpy(&rel, ins + 4, 4),
                      reinterpret_cast<intptr_t>(ins + 8) + rel == reinterpret_cast<intptr_t>(at(p.dm_clock_raw)));
   }))
FN(void begin_timing_frame(double elapsed), begin_scene_frame(scene_frame().serial + 1, elapsed))

static HK(capture_cursor, (int ch)->int64_t,
          const auto res = reinterpret_cast<int64_t(__fastcall*)(int)>(at(target::get().raw_cursor))(ch);
          WHEN(pending_capture, *pending_capture = {true, int32_t(res)}); return res);
static HK(
    present, ()->int64_t, const double t0 = seconds();
    WHEN(config.backgrounds.enabled() || profile::mode.load(std::memory_order_relaxed) == profile::Mode::Armed,
         backgrounds::update());
    WHEN(config.shutters.enabled(), shutters::update()); WHEN(config.fast_login, navigation::update_login());
    WHEN(config.keyboard_navigation, navigation::update());
    const bool routed = routing::suppress_legacy_compose(),
    ready = routed ? (routing::present_frame().presented != 0) : compose();
    WHEN(config.diagnostics, capture_diagnostic_frame());
    const double t1 = seconds(), res = double(routed ? 0 : original_present()), t2 = seconds();
    WHEN(profile::recording(), (profile::record(routed ? "Routed presentation" : "Frame prep", t0, t1),
                                WHEN(!routed, profile::record("Present", t1, t2)), profile::presented(t2)));
    static double last = 0, rep = 0, tot_comp = 0, tot_pres = 0, max_gap = 0;
    static unsigned frames = 0, ready_frames = 0; rep = rep ? rep : t2;
    WHEN(last, (note_present_interval(t2 - last), max_gap = std::max(max_gap, t2 - last),
                backgrounds::record_gap(t2 - last)));
    last = t2; ++frames; ready_frames += ready; tot_comp += t1 - t0; tot_pres += t2 - t1; if (t2 - rep >= 5.0) {
        log("Present callbacks %.2f Hz; output ready %u/%u; max gap %.2f ms; frame prep avg %.3f ms; Present "
            "avg %.3f ms",
            frames / (t2 - rep), ready_frames, frames, max_gap * 1000, tot_comp * 1000 / frames,
            tot_pres * 1000 / frames);
        backgrounds::report_uploads(),
            WHEN(config.diagnostics || config.note_smoothing, report_note_diagnostics(t2 - rep));
        report_animations(), rep = t2, frames = ready_frames = 0, tot_comp = tot_pres = max_gap = 0;
    } return int64_t(res));
static HK(frame, (int64_t win, int64_t st, void* arg3)->int64_t, profile::Scope span{"Game frame"};
          static thread_local double last = 0; const double now = seconds(); begin_timing_frame(last ? now - last : 0);
          track_scene_controller(reinterpret_cast<void*>(st)); last = now; begin_animation_frame();
          const auto res = original_frame(win, st, arg3); end_animation_frame(); end_scene_frame(); return res);
__declspec(noinline) static int64_t __fastcall afp(float dt, int type, unsigned arg) {
    return original_afp(_ReturnAddress() == at(target::get().afp_return) ? afp_step(scene_frame().elapsed) : dt, type,
                        arg);
}
static HK(
    audio, (unsigned ch, int idx)->int64_t, if (!scene_frame().serial) return original_audio(ch, idx);
    auto* fb = static_cast<uint32_t*>(at(target::get().audio_alternate)); const uint32_t prev = *fb; Capture cap;
    auto* prev_cap = std::exchange(pending_capture, &cap); const double t0 = profile::start();
    const auto res = original_audio(ch, idx); WHEN(t0, profile::record("Audio cursor", t0, seconds()));
    pending_capture = prev_cap; if (idx >= 0 && idx < 2) {
        auto& smp = samples[idx] = {};
        if (cap.called && cap.position > 0) {
            const auto* fmt =
                static_cast<uint8_t*>(at(target::get().audio_format)) + target::layout::audio_format_stride * idx;
            const int64_t prod = int64_t(*reinterpret_cast<const int16_t*>(fmt + target::layout::audio_bits)) *
                                 *reinterpret_cast<const int32_t*>(fmt + target::layout::audio_rate);
            const double ticks = prod >= 4 && prod <= INT32_MAX ? (double(cap.position) / (prod / 4)) * 300.0 : -1.0;
            WHEN(ticks >= 0 && ticks < INT32_MAX - 1.0 && std::abs(double(uint32_t(res)) - ticks) <= 0.5000001,
                 smp = {scene_frame().serial, uint32_t(res), ticks, true});
        }
    } if (ch == 2 && *fb == prev + 5 && uint32_t(res) == *fb) {
        const auto t = audio_fallback_frame == scene_frame().serial ? 0 : audio_fraction.advance(scene_frame().elapsed);
        return audio_fallback_frame = scene_frame().serial, *fb = prev + t;
    } WHEN(ch == 2, (audio_fraction.reset(), audio_fallback_frame = 0));
    return res);
static HK(
    song_filter, (unsigned char alt)->int64_t, if (!scene_frame().serial) return original_filter(alt);
    const auto& p = target::get(); auto* src = static_cast<uint32_t*>(at(alt ? p.audio_alternate : p.audio_main));
    const auto prev = *static_cast<uint32_t*>(at(p.song_previous));
    const auto* sc = *static_cast<uint32_t**>(at(p.scene_pointer));
    if (!alt && *src == 0 && prev > 0 && sc && sc[target::layout::scene_seek_index] == 0) {
        const auto t =
            filter_fallback_frame == scene_frame().serial ? 0 : filter_fraction.advance(scene_frame().elapsed);
        filter_fallback_frame = scene_frame().serial, *src = prev + t;
        const auto res = original_filter(alt), raw = *static_cast<int64_t*>(at(p.song_raw));
        return *static_cast<float*>(at(p.song_output)) = raw < 3 ? 0.f : float(raw + filter_fraction.remainder),
               *src = 0, res;
    } filter_fraction.reset();
    filter_fallback_frame = 0; const auto res = original_filter(alt), raw = *static_cast<int64_t*>(at(p.song_raw));
    const auto& smp = samples[alt ? 1 : 0];
    const double ticks = (smp.valid && smp.frame == scene_frame().serial && smp.integer == *src && raw == *src)
                             ? smp.ticks
                             : double(raw);
    *static_cast<float*>(at(p.song_output)) = raw < 3 ? 0.f : float(ticks); return res);

struct Patch {
    void* address;
    std::vector<uint8_t> before, after;
};
FN(static void require_bytes(uintptr_t va, const std::vector<uint8_t>& b),
   WHEN(memcmp(at(va), b.data(), b.size()) != 0,
        throw std::runtime_error("expected game instructions do not match; conflicting patch or different build")))
FN(
    void install_timing_and_present(), const auto& p = target::get();
    auto extra_hooks = std::move(pending_transaction_hooks); pending_transaction_hooks.clear();
    const auto cursor_call = p.cursor_call.signature.copy();
    require_bytes(p.present.address, p.present.signature.copy());
    const bool gf_ok = !config.note_smoothing || config.refresh <= 60 || valid_note_projection_callers(p);
    set_gf_projection_callers_valid(gf_ok);
    WHEN(config.note_smoothing && config.refresh > 60 && !gf_ok,
         log("GuitarFreaks note projection disabled: caller validation failed; DrumMania remains enabled"));
    auto diagnostics = note_diagnostic_hooks(); if (config.diagnostics) {
        const auto sel = selection_diagnostic_hooks();
        diagnostics.insert(diagnostics.end(), sel.begin(), sel.end());
    } const bool routed_render = routing::requested(),
                                                timing = config.refresh > 60;
    const auto opt_patches = routed_render                                                ? routed_render_patches()
                             : (config.disable_live2d || config.disable_side_compositing) ? live2d_patches()
                                                                                          : std::vector<Live2DPatch>{};
    for (const auto& pt : opt_patches) require_bytes(pt.address, pt.before); void** afp_slot = nullptr;
    const auto timers = timing ? timer_hooks() : std::vector<DiagnosticHook>{};
    auto scenes = timing ? scene_timing_hooks() : std::vector<DiagnosticHook>{};
    auto scene_patches = timing ? scene_timing_patches() : std::vector<const target::Patch*>{};
    const auto autoplay = detect_autoplay(config.autoplay);
    WHEN(hand_sync::ticks(config.hand_sync_ms) && autoplay == AutoplayMode::Off, hand_sync::configure(p, scenes));
    auto inline_hooks = timing ? scene_inline_hooks(autoplay != AutoplayMode::Off) : std::vector<InlineHook>{};
    guitar::configure(inline_hooks); guitar::register_extra_hooks(p, scenes, inline_hooks);
    WHEN(config.guitar_two_player,
         scenes.push_back(bind_hook(p.guitar_song_menu, reinterpret_cast<void*>(guitar::song_menu),
                                    reinterpret_cast<void**>(&guitar::native_menu))));
    characters::configure(p, scenes); notes::configure(p, scenes); notes::register_hit_effect_hooks(p, inline_hooks);
    shutters::configure(p, scenes);
    WHEN(config.fast_startup,
         (config.fast_startup = startup::configure(p, scenes, inline_hooks, scene_patches),
          log(config.fast_startup ? "Fast startup enabled" : "Fast startup unavailable: startup signatures differ")));
    auto append_ih =
        [&](std::vector<InlineHook> src) { inline_hooks.insert(inline_hooks.end(), src.begin(), src.end()); };
    WHEN(timing && (config.note_smoothing || config.diagnostics), append_ih(note_inline_hooks()));
    WHEN(timing && config.animation_timing, append_ih(animation_inline_hooks()));
    const auto animations = timing && config.animation_timing ? animation_hooks() : std::vector<DiagnosticHook>{};
    WHEN(timing && (config.note_smoothing || config.diagnostics) && !valid_dm_clock_reads(p),
         throw std::runtime_error("DM note clock reader does not reference the profiled raw source"));
    std::vector<PatchRange> ranges{{p.present.address, p.present.signature.length}};
    for (const auto* grp : std::initializer_list<const std::vector<DiagnosticHook>*>{&diagnostics, &timers, &scenes,
                                                                                     &animations}) for (const auto&
                                                                                                            h : *grp)
        require_bytes(h.address, h.signature),
    ranges.push_back({h.address, h.signature.size()});
    for (const auto& h : inline_hooks) require_bytes(h.site->address, h.site->signature.copy()),
    ranges.push_back({h.site->address, h.site->signature.length});
    for (const auto& pt : opt_patches) ranges.push_back({pt.address, pt.before.size()});
    for (const auto* pt : scene_patches) require_bytes(pt->address, pt->before.copy()),
    ranges.push_back({pt->address, pt->before.length});
    if (timing) {
        for (const auto* s : {&p.frame, &p.audio, &p.song_filter, &p.cursor_call})
            require_bytes(s->address, s->signature.copy()), ranges.push_back({s->address, s->signature.length});
        for (const auto* pt : {&p.frame_wait, &p.play_decrement})
            require_bytes(pt->address, pt->before.copy()), ranges.push_back({pt->address, pt->before.length});
        WHEN(!(afp_slot = import_ordinal(game, "afp-core.dll", target::layout::afp_ordinal)) ||
                 afp_slot != at(p.afp_import),
             throw std::runtime_error("AFP ordinal import not found at expected slot"));
        original_afp = reinterpret_cast<decltype(original_afp)>(*afp_slot),
        ranges.push_back({p.afp_import, sizeof(void*)});
    } for (const auto& pt : p.autoplay_patches)
        WHEN(autoplay != AutoplayMode::Off, ranges.push_back({pt.address, pt.before.length}));
    require_disjoint_patches(std::move(ranges)); std::vector<Patch> patches;
    for (const auto& pt : opt_patches) patches.push_back({at(pt.address), pt.before, pt.after});
    for (const auto* pt : scene_patches) patches.push_back({at(pt->address), pt->before.copy(), pt->after.copy()});
    std::vector<InlineBridge> bridges; bridges.reserve(inline_hooks.size()); for (const auto& h : inline_hooks) {
        auto br = prepare_inline_hook(h);
        patches.push_back({at(h.site->address), h.site->signature.copy(), br.replacement}),
            bridges.push_back(std::move(br));
    } for (size_t i = 0; autoplay != AutoplayMode::Off && i < p.autoplay_patches.size(); ++i) {
        const auto& pt = p.autoplay_patches[i];
        if (timing && i == target::autoplay_feedback_index) {
            auto br = prepare_autoplay_feedback(autoplay);
            patches.push_back({at(pt.address), (autoplay == AutoplayMode::External ? pt.after : pt.before).copy(),
                               std::move(br.replacement)}),
                bridges.push_back(std::move(br));
        } else if (autoplay == AutoplayMode::BuiltIn)
            patches.push_back({at(pt.address), pt.before.copy(), pt.after.copy()});
    } std::unique_ptr<void, FreeBridge>
        cursor_bridge;
    if (timing) {
        for (const auto* pt : {&p.frame_wait, &p.play_decrement})
            patches.push_back({at(pt->address), pt->before.copy(), pt->after.copy()});
        auto hook = &afp;
        Patch imp{afp_slot, std::vector<uint8_t>(8), std::vector<uint8_t>(8)};
        memcpy(imp.before.data(), afp_slot, 8), memcpy(imp.after.data(), &hook, 8), patches.push_back(std::move(imp));
    } WHEN(MH_Initialize() != MH_OK, throw std::runtime_error("MinHook initialization failed"));
    std::vector<void*> hooks; size_t applied = 0;
    auto add =
        [&](uintptr_t va, void* repl, void** orig) {
            void* tgt = at(va);
            WHEN(MH_CreateHook(tgt, repl, orig) != MH_OK,
                 throw std::runtime_error("MinHook cannot relocate a target function"));
            hooks.push_back(tgt);
        };
    try {
        add(p.present.address, reinterpret_cast<void*>(present), reinterpret_cast<void**>(&original_present));
        for (const auto* grp :
             std::initializer_list<const std::vector<DiagnosticHook>*>{&diagnostics, &animations, &timers, &scenes})
            for (const auto& h : *grp)
                add(h.address, h.replacement, h.original);
        if (timing) {
            add(p.frame.address, reinterpret_cast<void*>(frame), reinterpret_cast<void**>(&original_frame));
            add(p.audio.address, reinterpret_cast<void*>(audio), reinterpret_cast<void**>(&original_audio));
            add(p.song_filter.address, reinterpret_cast<void*>(song_filter),
                reinterpret_cast<void**>(&original_filter));
            uint8_t jmp[14]{0xff, 0x25};
            auto cap = +capture_cursor;
            memcpy(jmp + 6, &cap, 8),
                cursor_bridge.reset(allocate_code_near(at(p.cursor_call.address), jmp, sizeof(jmp)));
            const auto disp = reinterpret_cast<intptr_t>(cursor_bridge.get()) -
                              (reinterpret_cast<intptr_t>(at(p.cursor_call.address)) + 5);
            WHEN(disp < INT32_MIN || disp > INT32_MAX, throw std::runtime_error("audio bridge out of call range"));
            auto after = cursor_call;
            const int32_t rel = int32_t(disp);
            memcpy(after.data() + 1, &rel, 4), patches.push_back({at(p.cursor_call.address), cursor_call, after});
        }
        for (const auto& ex : extra_hooks) {
            WHEN(MH_CreateHook(ex.target, ex.replacement, ex.original) != MH_OK,
                 throw std::runtime_error("MinHook cannot relocate a registered extra target"));
            hooks.push_back(ex.target);
        }
        for (auto& pt : patches)
            WHEN((++applied, !write_memory(pt.address, pt.after.data(), pt.after.size())),
                 throw std::runtime_error("memory patch failed"));
        for (void* h : hooks)
            WHEN(MH_QueueEnableHook(h) != MH_OK, throw std::runtime_error("hook queue failed"));
        WHEN(MH_ApplyQueued() != MH_OK, throw std::runtime_error("hook activation failed"));
    } catch (...) {
        for (void* h : hooks)
            MH_DisableHook(h), MH_RemoveHook(h);
        while (applied) {
            auto& pt = patches[--applied];
            write_memory(pt.address, pt.before.data(), pt.before.size());
        }
        MH_Uninitialize();
        throw;
    }(void)cursor_bridge.release();
    for (auto& br : bridges)(void) br.memory.release();
    WHEN(hand_sync::ticks(config.hand_sync_ms),
         autoplay != AutoplayMode::Off
             ? log("Hand Sync inactive during AUTOPLAY")
             : log("Hand Sync: %u ms (%u ticks), judge at %s, replacement miss=%d", config.hand_sync_ms,
                   hand_sync::ticks(config.hand_sync_ms), config.hand_sync_judge_at_pick ? "pick" : "fret match",
                   config.hand_sync_replacement_miss));
    WHEN(autoplay != AutoplayMode::Off,
         log("AUTOPLAY: %s; Wailing uses %s", autoplay == AutoplayMode::External ? "detected patches.json" : "built in",
             timing ? "15 elapsed 60 Hz ticks" : "the native 15-frame queue"));
    log("Timing mode: %s",
        timing ? "elapsed-time menu/play timers, audio-anchored song clock, measured AFP delta; no fixed-FPS filter"
               : "original 60 Hz logic retained");
    WHEN(timing, log("Song selection: readiness follows AFP label interval [%s, %s); native scroll motion retained.",
                     p.selection_idle_label, p.selection_move_label));
    log("AnimationTiming=%u: %s", config.animation_timing,
        !timing || !config.animation_timing ? "animation hooks disabled"
        : config.animation_timing == 2      ? "60 Hz native/effect clocks with render interpolation (experimental)"
                                            : "60 Hz native/effect clocks (experimental)");
    log("NoteSmoothing=%d: %s", config.note_smoothing,
        config.note_smoothing && timing && gf_projection_callers_valid()
            ? "GuitarFreaks chart-note projection and DrumMania render-pass clocks; elapsed phase smoothing, +/-25 ms "
              "correction bound; raw song, judgment and audio clocks unchanged"
        : config.note_smoothing && timing
            ? "DrumMania render-pass smoothing active; GuitarFreaks caller validation failed; raw song, judgment and "
              "audio clocks unchanged"
        : config.note_smoothing
            ? "enabled preference is inactive at 60 Hz; raw song, judgment and audio clocks unchanged"
            : "disabled; original note projection retained");
    auto side_l2d =
        [](routing::Role role) {
            return (role == routing::Role::Left && routing::suppress_side_compositing(role) &&
                    !routing::suppress_live2d_draw(role))
                       ? "retained for results (ForceResultLive2D=1)"
                   : !routing::suppress_live2d_draw(role)             ? "drawn"
                   : routing::config().routes[unsigned(role)].enabled ? "skipped (RenderLive2D=0)"
                                                                      : "skipped (route off)";
        };
    routed_render
        ? (log("Routed Live2D draw: left %s, right %s; per-side gate at each side's screen callback, main/touch, model "
               "creation, shared Cubism updates and cleanup retained",
               side_l2d(routing::Role::Left), side_l2d(routing::Role::Right)),
           log("Routed compositing: left %s, right %s; DisableLive2D/DisableSideCompositing are legacy-mode only",
               routing::suppress_side_compositing(routing::Role::Left) ? "skipped (route off)" : "retained",
               routing::suppress_side_compositing(routing::Role::Right) ? "skipped (route off)" : "retained"))
        : (log("DisableLive2D=%d: %s", config.disable_live2d,
               config.disable_live2d
                   ? "left/right cabinet character creation disabled (3 guarded sites); saved selections retained"
               : config.disable_side_compositing
                   ? "optional left/right characters disabled through DisableSideCompositing; saved selections retained"
                   : "original character behavior retained"),
           log("DisableSideCompositing=%d: %s", config.disable_side_compositing,
               config.disable_side_compositing
                   ? "side video/effect compositing skipped (3 guarded sites: up to 4 copies and 2 draws); main and "
                     "touch retained; other side canvas work remains"
                   : "original side compositing retained"));
    WHEN(config.diagnostics,
         (log("Note diagnostics enabled (observation only). Ctrl+Shift+F8 saves main canvas/output BMPs beside the "
              "DLL; capture may briefly stall rendering."),
          log("Selection diagnostics enabled (observation only; scroll requests and shared list state, at most once "
              "per second)."))))
} // namespace gd
#undef HK
#undef FN
#undef WHEN
