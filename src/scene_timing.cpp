#include "scene_timing.h"
#include "animation_clock.h"
#include "animations.h"
#include "mod.h"
#include "scene_timeline.h"
#include "timing_math.h"
#include <algorithm>
#include <cstring>
#include <intrin.h>

#define WHEN(c, ...) ((void)((c) && ((__VA_ARGS__), 1)))
#define FN(sig, ...)                                                                                                   \
    sig {                                                                                                              \
        __VA_ARGS__;                                                                                                   \
    }
#define HK(name, sig, ...) constexpr auto name = +[] sig { __VA_ARGS__; }
#define IH(name, ...)                                                                                                  \
    constexpr auto name = +[](Ctx& c) {                                                                                \
        (void)c;                                                                                                       \
        __VA_ARGS__;                                                                                                   \
    }
#define H(site, ...)                                                                                                   \
    h.push_back({&(site), [](Ctx& c) {                                                                                 \
                     (void)c;                                                                                          \
                     __VA_ARGS__;                                                                                      \
                 }})
#define B(arr, fn) bind_sites(h, (arr), (fn))

namespace gd {
namespace {
namespace L = target::layout;
using Ctx = InlineContext;
constexpr auto& P = target::get;
thread_local SceneFrame frame;
template <class T = uint32_t>
FN(T& mem(uintptr_t va), return memory<T>(va))
template <class T = uint32_t>
FN(T& fld(void* p, ptrdiff_t off = 0), return *reinterpret_cast<T*>(static_cast<uint8_t*>(p) + off))
template <class T = uint32_t>
FN(T& fld(uintptr_t p, ptrdiff_t off = 0), return *reinterpret_cast<T*>(p + off))
FN(void jmp(Ctx& c, uintptr_t va), c.ip = reinterpret_cast<uintptr_t>(at(va)))
    FN(void set_ymm(Ctx& c, unsigned r, float v, bool z = false), memset(c.ymm(r) + (z ? 0 : 16), 0, z ? 32 : 16);
       memcpy(c.ymm(r), &v, 4)) FN(float get_ymm(Ctx& c, unsigned r), float v; memcpy(&v, c.ymm(r), 4); return v)
        FN(void with_site(Ctx& c, const auto& list, auto&& fn), const auto i = resolve_site(c, list);
           WHEN(i < list.size(), fn(i))) FN(DiagnosticHook hk(const target::Site& s, auto* fn, auto** orig),
                                            return bind_hook(s, reinterpret_cast<void*>(fn),
                                                             reinterpret_cast<void**>(orig)))
            FN(uint32_t tl_begin(SceneTimeline& tl, uint32_t age, uint32_t st = 0),
               return frame.active ? tl.begin(age, st, frame.serial, frame.elapsed)
                                   : age + 1) template <class Map, class T>
            FN(uint32_t step_up(Map& map, T& val, uint32_t id = 0, uint64_t cap = INT32_MAX, double scale = 1.0),
               if (!frame.active) return uint32_t(++val);
               auto& clk = map[&val];
               clk.finish(val = T(std::min<uint64_t>(cap, uint64_t(val) + clk.advance(val, id, frame.serial,
                                                                                      frame.elapsed* scale))));
               return uint32_t(val))
            template <class Map, class T>
            FN(uint32_t step_down(Map& map, T& val, bool on = frame.active, uint32_t id = 0),
               if (!on) return uint32_t(--val);
               auto& clk = map[&val];
               clk.finish(val = T(val - std::min<uint32_t>(val, clk.advance(val, id, frame.serial, frame.elapsed))));
               return uint32_t(val))
            struct NativeCounter : ElapsedNativeCounter {
    FN(void set(uint32_t v, uint32_t st = 0), expected = v; identity = st)
    FN(uint32_t step(uint32_t v, uint32_t st = 0), return advance(v, st, frame.serial, frame.elapsed))
    FN(void inc(uint32_t& v, uint32_t st = 0), v += step(v, st); set(v, st))
    FN(void reconcile(uint32_t bef, uint32_t& aft, uint32_t mod = 0),
       const auto t = (aft == (mod ? (bef + 1) % mod : bef + 1)) ? step(bef) : UINT32_MAX;
       t == UINT32_MAX ? reset(aft, 0, frame.serial) : set(aft = mod ? uint32_t((uint64_t(bef) + t) % mod) : bef + t))
};

thread_local NativeCounter song_delay, shared[3], light_phase[3], lobby_clock, match_clock, chat_clock, send_clock;
thread_local ElapsedCounter bookkeeping_clock, pattern_clock;
thread_local uint32_t pattern_expected = 0;
thread_local bool pattern_active = false;
int64_t(__fastcall* original_song_start)(unsigned char);
uint64_t(__fastcall* original_light)(uintptr_t, uintptr_t, uintptr_t);
int64_t(__fastcall* original_bookkeeping)();
void(__fastcall* original_pattern)(), (__fastcall * original_lobby)(), (__fastcall * original_match)();
int64_t(__fastcall* original_secondary)(int, void*);
uint64_t(__fastcall* original_tally)();
void*(__fastcall* original_repeat)();
thread_local SceneTimeline tally_clock;
thread_local std::array<SceneTimeline::Event, 6> tally_events;

struct SecondaryClock {
    NativeCounter age, remaining;
    uint32_t displayed_age = 0;
    bool cross20 = false;
};
struct RepeatClock {
    ElapsedCounter clock;
    uint32_t age = 0, output = 0;
    bool held = false;
};
struct ControllerClock {
    ElapsedCounter clock;
    uintptr_t table = 0;
    uint32_t index = 0, phase = 0, ticks = 0, update = 0, draw = 0;
};
thread_local FlatMap<void*, SecondaryClock> secondary_clocks;
thread_local FlatMap<void*, NativeCounter> preview_clocks, hit_clocks, speed_clocks, res_clocks, eff_clocks,
    song_clocks, svc_clocks, svc_deadlines, sys_clocks, tut_clocks, dm_delays, sum_clocks, arena_clocks;
thread_local FlatMap<void*, RepeatClock> repeat_clocks;
thread_local FlatMap<void*, ControllerClock> controller_clocks;

HK(tally, ()->uint64_t, const auto& p = P();
   if (!frame.active || !mem<uint8_t>(p.tally_enabled)) return original_tally();
   mem(p.tally_age) = tally_clock.begin(mem(p.tally_age), mem(p.tally_state), frame.serial, frame.elapsed);
   const auto res = original_tally(); tally_clock.synchronize(mem(p.tally_age), mem(p.tally_state), frame.serial);
   return res);
IH(tally_event, const auto& p = P(); with_site(c, p.tally_events, [&](size_t i) {
       const auto t = p.tally_events[i].tick;
       if (!frame.active)
           return c.cmp32(mem(p.tally_age), t);
       tally_clock.synchronize(mem(p.tally_age), mem(p.tally_state), frame.serial);
       const bool ok = tally_clock.event(tally_events[i], t) &&
                       !(i + 1 < p.tally_events.size() - 1 && tally_clock.value >= p.tally_events[i + 1].tick);
       c.cmp32(ok ? t : t + 1, t);
   }));
FN(void net_step(NativeCounter& clk, uintptr_t va, uint32_t st, bool run), !frame.active ? WHEN(run, ++mem(va))
                                                                           : run         ? clk.inc(mem(va), st)
                                                                                 : clk.reset(mem(va), st, frame.serial))
FN(void net_end(NativeCounter& clk, uintptr_t va, uint32_t st),
   WHEN(frame.active && (mem(va) != clk.expected || st != clk.identity), clk.reset(mem(va), st, frame.serial)))
HK(lobby, (), const auto& p = P(); const auto st = mem(p.lobby_state);
   net_step(lobby_clock, p.lobby_age, st, mem<uint8_t>(p.lobby_active) && (st == 4 || st == 5)); original_lobby();
   net_end(lobby_clock, p.lobby_age, mem(p.lobby_state)));
HK(match_update, (), const auto& p = P(); const bool act = mem<uint8_t>(p.match_active) != 0;
   const auto st = mem(p.match_state); net_step(match_clock, p.match_age, st, act&& st == 5);
   net_step(send_clock, p.chat_send_age, st, act&& st == 3 && mem(p.network_connection) != 4);
   net_step(chat_clock, p.chat_age, 0, act); original_match(); const auto nst = mem(p.match_state);
   net_end(match_clock, p.match_age, nst); net_end(send_clock, p.chat_send_age, nst);
   net_end(chat_clock, p.chat_age, 0));
IH(controller_sample, with_site(c, P().controller_time_reads, [&](size_t i) {
       const uintptr_t b = i == 0 ? c.rdx : i == 1 ? c.rcx : i == 2 ? c.rbx : c.r15;
       const uint32_t t = frame.active ? (track_scene_controller(reinterpret_cast<void*>(b)),
                                          controller_clocks[reinterpret_cast<void*>(b)].ticks)
                                       : fld(b, i == 3 ? L::controller_draw_age : L::controller_update_age);
       const auto prod = uint64_t(uint32_t(c.rax)) * t;
       i < 2 ? (void)((i == 0 ? c.r15 : c.rdi) = t, c.r9 = L::service_render_height)
             : (void)(c.rax = uint32_t(prod), c.rdx = uint32_t(prod >> 32) >> (i == 2 ? 5 : 3));
   }));
HK(
    option_repeat, ()->void*, if (!frame.active) return original_repeat();
    auto* held = reinterpret_cast<uint32_t*>(mem<uint8_t*>(P().option_object) + L::option_held);
    std::array<uint32_t, L::option_repeat_count> bef; std::copy_n(held, bef.size(), bef.begin());
    auto* res = original_repeat(); for (size_t i = 0; i < bef.size(); ++i) {
        auto& s = repeat_clocks[held + i];
        if (!held[i])
            s.held = false, s.age = s.output = 0, s.clock.reset(frame.serial);
        else if (!s.held || bef[i] != s.output || s.clock.seen + 1 < frame.serial)
            s.clock.reset(frame.serial), s.age = s.output = held[i] = 1, s.held = true;
        else {
            const auto t = s.clock.advance(frame.serial, frame.elapsed, 60, false);
            s.age = uint32_t(std::min<uint64_t>(UINT32_MAX, uint64_t(s.age) + t));
            s.output = held[i] = t && s.age >= 15 ? 15 : 2;
        }
    } return res);
IH(speed_step, const unsigned pl = resolve_site(c, P().speed_steps) == 2 ? 1 : 0;
   auto& age = fld<uint8_t>(c.r11, L::option_speed_age + pl);
   const uint32_t id = fld<uint8_t>(c.r11, L::option_speed + pl) |
                       (uint32_t(fld<uint8_t>(c.r11, L::option_speed_previous + pl)) << 8);
   !frame.active
       ? (void)++age
       : speed_clocks[&age].set(age = uint8_t(std::min(16U, unsigned(age) + speed_clocks[&age].step(age, id))), id));
IH(preview_position, with_site(c, P().preview_steps, [&](size_t i) {
       auto& val = fld<int32_t>(c.r8 + c.rcx * 4 + L::preview_positions + i * 4);
       if (!frame.active)
           return (void)--val;
       auto& clk = preview_clocks[&val];
       const auto t = clk.step(uint32_t(val));
       WHEN(t, val = L::preview_wrap -
                     int32_t(((int64_t(L::preview_wrap) - val + t) % L::preview_period + L::preview_period) %
                             L::preview_period));
       clk.set(uint32_t(val));
   }));
IH(preview_sample, const size_t idx = resolve_site(c, P().preview_samples);
   auto* ptr = &fld<int32_t>(idx == 2 ? c.r9 + c.rax : c.rcx + c.rax * 4 + L::preview_positions);
   const auto* pc = (frame.active && config.animation_timing == 2) ? preview_clocks.find_ptr(ptr) : nullptr;
   const float ph = (pc && pc->clock.seen == frame.serial && pc->expected == uint32_t(*ptr)) ? float(pc->clock.phase)
                                                                                             : 0.f;
   set_ymm(c, idx == 1 ? 1 : 0, float(*ptr) - ph));
HK(secondary, (int player, void* obj)->int64_t, if (!frame.active || !obj) return original_secondary(player, obj);
   auto& age = fld(obj, L::secondary_age); const auto st = fld(obj, L::secondary_state), bef = age;
   auto& clk = secondary_clocks[obj];
   const bool rst = !clk.age.initialized || clk.age.expected != age || clk.age.identity != st; clk.age.inc(age, st);
   clk.displayed_age = age; clk.cross20 = age >= 20 && (bef < 20 || (rst && bef == 20));
   const auto res = original_secondary(player, obj); const auto nst = fld(obj, L::secondary_state);
   WHEN(nst != st || age != clk.age.expected, clk.age.reset(age, nst, frame.serial)); return res);
template <bool Long>
FN(
    void hit_effect(Ctx& c), auto& val = Long ? fld(c.r8, L::hit_long_age) : fld(c.rbx); if (!frame.active)++ val;
    else {
        auto& clk = hit_clocks[&val];
        const bool fresh = !clk.initialized || clk.expected != val || clk.clock.seen + 1 < frame.serial;
        const auto t = clk.step(val);
        clk.set(val = uint32_t(std::min<uint64_t>(Long ? 13 : 8, uint64_t(val) + (fresh ? 1 : t))));
    } Long
        ? (void)(c.rax = val)
        : c.cmp32(val, 7))
IH(secondary_countdown, void* obj = reinterpret_cast<void*>(c.rbx); auto& val = fld(obj, L::secondary_countdown);
   const auto st = fld(obj, L::secondary_state);
   !frame.active
       ? (void)--val
       : secondary_clocks[obj].remaining.set(val -= std::min(val, secondary_clocks[obj].remaining.step(val, st)), st);
   c.rax = val);
HK(song_start, (unsigned char alt)->int64_t, auto& delay = mem(P().song_start_delay);
   const auto st = mem(P().song_start_state);
   if (!frame.active) return (st == 3 ? ++delay : 0), original_song_start(alt);
   st == 3 ? song_delay.inc(delay, st) : song_delay.reset(delay, st, frame.serial);
   const auto res = original_song_start(alt); const auto nst = mem(P().song_start_state);
   WHEN(nst != st || delay != song_delay.expected, song_delay.reset(delay, nst, frame.serial)); return res);
HK(light, (uintptr_t a, uintptr_t b, uintptr_t c)->uint64_t, if (!frame.active) return original_light(a, b, c);
   const auto& p = P(); auto& age = mem(p.light_age), &col = mem(p.light_color), &br = mem(p.light_brightness);
   const uint32_t bef[]{age, col, br}; const auto res = original_light(a, b, c); light_phase[0].reconcile(bef[0], age);
   light_phase[1].reconcile(bef[1], col); light_phase[2].reconcile(bef[2], br, L::light_period); return res);
HK(
    pattern, (), const auto& p = P(); if (!frame.active || !mem<uint8_t>(p.light_pattern_enabled) ||
                                          mem(p.light_pattern_mode) != 1) return (void)(pattern_active = false),
                                      original_pattern();
    auto& idx = mem(p.light_pattern_index);
    const uint32_t due = (!pattern_active || idx != pattern_expected || pattern_clock.seen + 1 < frame.serial)
                             ? (pattern_clock.reset(frame.serial), 1U)
                             : pattern_clock.advance(frame.serial, frame.elapsed, 60.0 / L::light_pattern_step, false);
    pattern_active = true; if (due) {
        idx += due - 1;
        const auto saved = std::exchange(mem(p.light_color), 0U);
        original_pattern(), mem(p.light_color) = saved;
    } pattern_expected = idx);
__declspec(noinline) int64_t __fastcall bookkeeping() {
    return (!frame.active || _ReturnAddress() != at(P().bookkeeping_return))
               ? original_bookkeeping()
               : (WHEN(!bookkeeping_clock.seen, bookkeeping_clock.reset(frame.serial)),
                  bookkeeping_clock.advance(frame.serial, frame.elapsed, 1.0 / 60.0, false) ? original_bookkeeping()
                                                                                            : 0);
}

namespace timers_ns {
using Update = int64_t(__fastcall*)();
Update originals[3]{}, original_clear{};
int64_t(__fastcall* original_set)(unsigned){};
int64_t(__fastcall* original_play)(int64_t, int64_t){};
ElapsedCounter menu_clock, play_clock;
int expected_menu = 0, expected_subtick = 0, expected_play = 0, expected_mode = 0;
struct EntryClock {
    ElapsedNativeCounter elapsed;
    uint32_t before = 0;
    bool warned = false;
};
thread_local FlatMap<uint32_t*, EntryClock> entry_clocks;
FN(uint64_t& entry_reg(Ctx& c, target::EntryRegister r),
   uint64_t* const regs[]{nullptr, &c.rax, &c.rcx, &c.r8, &c.rbx, &c.rsi, &c.rdi, &c.r14, &c.r15, &c.rbp};
   return *regs[size_t(r)])
IH(entry_step, using T = target::EntryTail; with_site(c, P().entry_steps, [&](size_t idx) {
       const auto& s = P().entry_steps[idx];
       const auto addr = entry_reg(c, s.base) + s.offset + (s.tail == T::IndexRdi ? c.rbp * 4 : 0);
       auto& val = fld(addr);
       const auto old = val;
       if (frame.active) {
           auto& clk = entry_clocks[&val];
           const bool fresh = clk.elapsed.restarted(old, 0, frame.serial);
           WHEN(fresh, clk.warned = false), WHEN(fresh || clk.elapsed.clock.seen != frame.serial, clk.before = old);
           clk.elapsed.finish(val = old - std::min(old, clk.elapsed.advance(old, 0, frame.serial, frame.elapsed)));
       } else
           val = old - 1;
       WHEN(s.tail == T::SaveR12CmpEdi, c.r12 = uint32_t(c.rax));
       WHEN(s.output != target::EntryRegister::None, entry_reg(c, s.output) = val);
       s.tail == T::BeforeDecR8 ? (void)(c.r8 = uint32_t(val + 1)) : c.step32(val, true);
       WHEN(s.tail == T::MagicEax, c.rax = 0x88888889U), WHEN(s.tail == T::IndexRdi, c.rdi = addr);
       WHEN(s.tail == T::CmpEdi || s.tail == T::SaveR12CmpEdi, c.cmp32(val, uint32_t(c.rdi)));
   }));
IH(entry_display, const auto& p = P(); with_site(c, p.entry_displays, [&](size_t idx) {
       c.cmp32(uint32_t(c.rcx), 59);
       const auto pl = frame.active ? uint32_t(entry_reg(c, p.entry_displays[idx].player)) : 2U;
       const auto owner = pl < 2 ? mem<uintptr_t>(p.entry_owner) : 0;
       WHEN(!(owner ? (fld<int>(owner, L::entry_display_cache + pl * 4) != int32_t(c.rdx)) : (uint32_t(c.rcx) == 59)),
            jmp(c, p.entry_displays[idx].skip));
   }));
IH(entry_warning, auto& val = fld(c.rsi, L::entry_warning_counter); c.cmp32(val, 1200); bool due = val == 1200;
   WHEN(frame.active, entry_clocks[&val].warned |=
                      (due = !entry_clocks[&val].warned && entry_clocks[&val].before > 1200 && val <= 1200));
   WHEN(!due, jmp(c, P().entry_warning_skip)));
template <size_t I>
FN(int64_t __fastcall update_slot(), const auto& p = P();
   auto& cnt = mem<int>(p.menu_subtick), &rem = mem<int>(p.menu_seconds);
   WHEN(rem != expected_menu || cnt != expected_subtick, menu_clock.reset(frame.serial)); cnt = 0;
   auto res = originals[I]();
   for (auto due = std::min(menu_clock.advance(frame.serial, frame.elapsed, 1.0, mem<uint8_t>(p.menu_paused) != 0),
                            uint32_t(std::max(rem, 0)) + 1U);
        due--;) cnt = 79,
   res = originals[I]();
   expected_subtick = cnt = std::clamp(int(menu_clock.phase * 80.0), 0, 79); expected_menu = rem; return res)
FN(void reset_menu(), menu_clock.reset(frame.serial); expected_menu = mem<int>(P().menu_seconds);
   expected_subtick = mem<int>(P().menu_subtick))
    HK(set_timer, (unsigned v)->int64_t, v = unsigned(original_set(v)); reset_menu(); return int64_t(int32_t(v)));
HK(clear_timer, ()->int64_t, const auto r = original_clear(); reset_menu(); return r);
HK(play_timer, (int64_t a, int64_t b)->int64_t, const auto& p = P(); auto& rem = mem<int>(p.play_ticks);
   const int mode = mem<int>(p.play_mode);
   WHEN(rem != expected_play || mode != expected_mode, play_clock.reset(frame.serial));
   const bool paused = !mode || mem<uint8_t>(p.play_paused) || rem <= 0;
   const auto ticks = play_clock.advance(frame.serial, frame.elapsed, 60.0, paused);
   WHEN(!paused, rem -= int(std::min(ticks, uint32_t(rem)))); expected_play = rem; expected_mode = mode;
   const auto bef = shared_counter_snapshot(); const auto res = original_play(a, b); finish_shared_counters(bef);
   return res);
} // namespace timers_ns

namespace result_ns {
thread_local SceneTimeline result_clock, color_clock, battle_clock;
thread_local std::array<SceneTimeline::Event, 13> result_events;
thread_local std::array<SceneTimeline::Event, 10> battle_events;
thread_local std::array<SceneTimeline::Event, 5> battle_sequence;
thread_local std::array<bool, 3> battle_cross20;
FN(bool active(), return frame.active && result_clock.initialized && result_clock.clock.seen == frame.serial)
FN(bool b_active(), return frame.active && battle_clock.initialized && battle_clock.clock.seen == frame.serial)
FN(void sync(), result_clock.synchronize(mem(P().result_age), mem(P().result_state), frame.serial);
   color_clock.synchronize(mem(P().result_color), 0, frame.serial))
FN(void b_sync(), battle_clock.synchronize(mem(P().battle_age), mem(P().battle_state), frame.serial))
IH(result_event, const auto& p = P(); with_site(c, p.result_events, [&](size_t idx) {
       const auto age = mem(p.result_age), pt = p.result_events[idx].tick;
       const bool due = active() ? (sync(), result_clock.event(result_events[idx], pt)) : age == pt;
       idx < 9 ? c.cmp32(due ? pt : pt + 1, pt)
               : (c.cmp32(age, pt), jmp(c, due ? p.result_event_yes[idx - 9] : p.result_event_no[idx - 9]));
   }));
IH(result_period, const auto& p = P(); with_site(c, p.result_periods, [&](size_t i) {
       if (i < 2)
           return !active() ? c.cmp32(mem(p.result_age), uint32_t(c.rax))
                            : (sync(), c.cmp32(result_clock.periods(0, 3) ? 0 : 1, 0));
       c.cmp32(uint32_t(c.rcx), 15);
       jmp(c, (active() ? (sync(), color_clock.periods(15, 40) != 0) : uint32_t(c.rcx) == 15) ? p.result_color_yes
                                                                                              : p.result_color_no);
   }));
IH(result_countdown, with_site(c, P().result_countdowns, [&](size_t i) {
       auto& val = fld(c.r12 + c.rsi * 4 + L::result_countdown_offsets[i]);
       const auto bef = val;
       c.rax = step_down(res_clocks, val, active()), c.cmp32((active() ? bef > 1 && val <= 1 : val == 1) ? 1 : 2, 1);
   }));
IH(result_countup, with_site(c, P().result_countups, [&](size_t i) {
       auto adv = [&](int32_t val, int32_t stp, int32_t goal, uint32_t start) {
           const uint32_t t = active() ? (sync(), result_clock.steps_from(start)) : 1;
           return uint32_t(int32_t(std::clamp(int64_t(val) + int64_t(stp) * t, int64_t(INT32_MIN), int64_t(goal))));
       };
       if (i < 2) {
           const auto s =
               fld<int32_t>(i == 0 ? c.rbx + L::result_countup_step : c.rbx + c.r9 + L::result_countup1_step);
           c.cmp32(uint32_t(c.rcx = adv(int32_t(c.rcx), s, int32_t(c.rdx), i == 0 ? 6 : 21)), uint32_t(c.rdx));
       } else if (i == 2)
           c.cmp32(uint32_t(c.rax = adv(int32_t(c.r8), int32_t(c.rdx), int32_t(c.rcx), 0)), uint32_t(c.rcx));
       else
           mem(P().result_gauges + 8 + c.rbp * 4) =
               uint32_t(c.rax = adv(int32_t(c.rcx), int32_t(c.rdx), int32_t(c.rdi), 0));
   }));
IH(battle_event, const auto& p = P(); with_site(c, p.battle_events, [&](size_t i) {
       const auto& ev = p.battle_events[i];
       const auto age = mem(p.battle_age);
       bool due = age == ev.tick;
       WHEN(b_active(), (b_sync(), due = battle_clock.event(battle_events[i], ev.tick),
                         WHEN(i == 7 && age >= 32, battle_clock.event(battle_events[8], 32))));
       c.cmp32(age, ev.tick);
       auto next = due ? ev.yes : ev.no;
       WHEN(i == 4 && age >= 20,
            (WHEN(due, reinterpret_cast<void(__fastcall*)(void*, const char*)>(at(p.animation_label))(
                           mem<void*>(p.battle_intro_object), static_cast<const char*>(at(p.label_in)))),
             next = p.battle_intro_late));
       jmp(c, next);
   }));
IH(battle_numbers, const auto& p = P(); with_site(c, p.battle_numbers, [&](size_t i) {
       const uintptr_t cat = p.battle_scores + i * L::battle_score_category_stride;
       mem(cat) = uint32_t(c.r14), c.r9 = uint32_t(c.rsi);
       if (!b_active())
           return;
       b_sync();
       bool counting = false;
       const auto early = battle_clock.steps_from(0) - battle_clock.steps_from(40),
                  late = battle_clock.steps_from(40) - battle_clock.steps_from(60);
       for (size_t pl = 0; pl < 2; ++pl) {
           const auto base = cat + pl * L::battle_player_stride;
           mem(base) = 1;
           const auto init = mem<int32_t>(base + L::battle_score_initial),
                      goal = mem<int32_t>(base + L::battle_score_goal);
           auto& val = mem<int32_t>(base + L::battle_score_value);
           bool init_done = false;
           if (early) {
               const int64_t raw = int64_t(val) + int64_t(std::max(init / 31, 1)) * early;
               init_done = raw > init, val = int32_t(std::min(raw, int64_t(init))),
               counting |= battle_clock.value < 40 && !init_done;
           }
           if (late) {
               const int64_t raw = int64_t(val) + int64_t(std::max(goal - init / 20, 1)) * late;
               val = int32_t(std::min(raw, int64_t(goal))), counting |= battle_clock.value < 60 && raw <= goal;
           }
           WHEN(battle_clock.value >= 60, val = goal);
           auto cp = [&](size_t off) {
               mem<int32_t>(base + off + L::battle_score_property_display) = mem<int32_t>(base + off);
           };
           WHEN(init_done || battle_clock.value >= 40, cp(L::battle_score_property0));
           WHEN(battle_clock.value >= 40, cp(L::battle_score_property1));
           WHEN(battle_clock.value >= 60, cp(L::battle_score_property2));
       }
       c.r9 = counting ? 1 : 0, jmp(c, p.battle_number_next[i]);
   }));
IH(battle_number_cue, const auto& p = P(); with_site(c, p.battle_number_cues, [&](size_t i) {
       jmp(c, (b_active() ? (b_sync(), battle_clock.periods(1, 4) != 0) : uint32_t(c.rax) == uint32_t(c.r14))
                  ? p.battle_number_cue_yes[i]
                  : p.battle_number_cue_no[i]);
   }));
IH(battle_countdown_step, const auto& p = P(); with_site(c, p.battle_countdowns, [&](size_t i) {
       auto& val = mem(p.battle_counter0 + (2 - i) * 4);
       const auto bef = val;
       step_down(res_clocks, val, b_active()), battle_cross20[i] = bef > 20 && val <= 20 && val > 0;
       WHEN(i == 2, c.rax = val), c.cmp32(val, 0);
   }));
IH(battle_countdown_cue, const auto& p = P(); with_site(c, p.battle_countdown_cues, [&](size_t i) {
       const bool due = b_active() ? battle_cross20[i] : mem(p.battle_counter0 + (2 - i) * 4) == 20;
       c.cmp32(due ? 20 : 21, 20), WHEN(i == 2, jmp(c, due ? p.battle_countdown_last_yes : p.battle_countdown_last_no));
   }));
} // namespace result_ns

namespace effect_ns {
thread_local AnimationClock gf_effect_clock;
thread_local int gf_effect_expected = 0;
thread_local SceneTimeline ending;
thread_local SceneTimeline::Event ending_cue;
struct {
    uint64_t serial = 0;
    int expected = 0;
    double value = 0;
    bool initialized = false;
} thread_local spinner_alpha;
struct EffectClock {
    AnimationClock clock;
    int32_t expected = 0;
};
thread_local FlatMap<void*, EffectClock> short_effects;
thread_local FlatMap<void*, uint64_t> float_frames;

IH(overlay_age, const auto& p = P(); auto& age = mem(p.overlay_age);
   const bool down = resolve_site(c, p.overlay_age_steps) == 1;
   if (!frame.active) return c.step32(age = down ? age - 1 : age + 1, down);
   const auto kind = mem(p.result_request_code), id = mem(p.result_request_active) | (kind << 8);
   auto& clk = eff_clocks[&age]; const bool fresh = !clk.initialized || clk.expected != age || clk.identity != id ||
                                                    clk.clock.seen + 1 < frame.serial;
   const auto amt = clk.advance(age, id, frame.serial, frame.elapsed) + (fresh && !down ? 1 : 0);
   const uint32_t lim = (kind == 1 || kind == 4 || kind == 6 || kind == 7 || kind == 13) ? INT32_MAX : 45;
   clk.finish(age = down ? age - std::min(age, amt) : uint32_t(std::min<uint64_t>(lim, uint64_t(age) + amt)));
   c.step32(age, down));
IH(effect_age, with_site(c, P().effect_age_steps, [&](size_t i) {
       step_up(eff_clocks, mem(P().effect_ages[i]), 0, i == 2 ? 60ULL : UINT32_MAX);
   }));
IH(gf_overlay_counter, const auto& p = P(); with_site(c, p.gf_overlay_counters, [&](size_t i) {
       auto& val = mem(p.gf_overlay_counter_values[i] + c.r10);
       step_down(eff_clocks, val, frame.active,
                 p.gf_overlay_counter_identities[i] ? mem(p.gf_overlay_counter_identities[i] + c.r10) : 0);
       c.rax = i == 1 ? mem<uintptr_t>(p.gf_overlay_counter_object + c.rbx * 8) : val, WHEN(i == 2, c.rcx = 362);
   }));
IH(gf_overlay_fade, const auto& p = P(); with_site(c, p.gf_overlay_fades, [&](size_t i) {
       auto& val = mem<float>(p.gf_overlay_alphas[i / 2] + c.r10);
       float amt = get_ymm(c, 6);
       WHEN(frame.active, (amt = float(float_frames[&val] + 1 == frame.serial ? frame.elapsed * 60 * amt : 0),
                           float_frames[&val] = frame.serial));
       val += i % 2 ? -amt : amt, WHEN(frame.active, val = std::clamp(val, 0.f, 1.f));
       set_ymm(c, 0, val), WHEN(i % 2 == 0, jmp(c, p.gf_overlay_fade_next[i / 2]));
   }));
} // namespace effect_ns

IH(song_local_wait, auto& val = fld(c.r9, L::song_local_wait); const auto old = val;
   step_up(song_clocks, val, fld(c.r9, L::song_state)); c.rcx = frame.active ? val : old; c.rax = val);
IH(song_hold, c.cmp32(step_up(song_clocks, fld(c.rcx + c.rbx)), 60));
IH(song_exit_age, const auto val = step_up(song_clocks, mem(P().song_exit_age));
   WHEN(resolve_site(c, P().song_exit_steps) == 1, (c.rax = val, ++fld(c.r8, L::song_ordinal))));

namespace service_ns {
thread_local AnimationClock poll_clock;
thread_local uint32_t poll_expected = 0;
thread_local SceneTimeline qc_clock, card_clock;

IH(dialog, const auto& p = P(); auto& age = mem(p.service_dialog_age);
   const auto old = age, id = mem(p.service_dialog_state); auto& clk = svc_clocks[&age];
   const bool first = !clk.initialized || clk.expected != age || clk.identity != id ||
                      clk.clock.seen + 1 < frame.serial;
   step_up(svc_clocks, age, id); WHEN(frame.active && first, clk.finish(++age)); c.rax = age;
   set_ymm(c, 0, float(frame.active ? age - 1 : old), true));
IH(word_countdown, with_site(c, P().service_word_steps,
                             [&](size_t i) { c.rax = step_down(svc_clocks, mem<uint16_t>(P().service_words[i])); }));
IH(io, const auto i = resolve_site(c, P().service_io_steps);
   WHEN(i == 0, (c.rax = step_down(svc_clocks, fld(c.rbx)), fld(c.rbx, L::service_io_pending) = uint32_t(c.r15)));
   WHEN(i == 1, c.rax = step_down(svc_clocks, fld(c.rbx, L::service_io_pending)));
   WHEN(i == 2, (c.rax = step_up(svc_clocks, fld(c.rbx, L::service_io_hold)), jmp(c, P().service_io_next))));
IH(poll, const auto& p = P(); with_site(c, p.service_poll_steps, [&](size_t i) {
       auto& val = mem(p.service_poll_age);
       const auto old = val,
                  amt = frame.active ? poll_clock.advance(frame.serial, frame.elapsed, val != poll_expected) : 1U;
       c.rax = poll_expected = val = uint32_t(std::min<uint64_t>(INT32_MAX, uint64_t(val) + amt));
       jmp(c, (frame.active ? ((uint64_t(val) + 1) / 2 != (uint64_t(old) + 1) / 2) : (val & 1) != 0)
                  ? p.service_poll_yes[i]
                  : p.service_poll_no[i]);
   }));
IH(qc_native_step, WHEN(!frame.active, c.step32(++mem(P().qc_age))));
IH(card_release, auto& age = fld(c.rbx); step_up(svc_clocks, age);
   resolve_site(c, P().card_release_steps) == 0
       ? c.cmp32(mem(P().card_release_enabled), 0)
       : (c.step32(age), (void)(fld(c.rbx, P().card_release_state_offset) = 2)));
template <bool R8>
FN(void card_err_step(Ctx& c), auto& reg = R8 ? c.r8 : c.rax;
   c.step32(uint32_t(reg = mem(P().card_error_age) = tl_begin(card_clock, uint32_t(reg)))))
} // namespace service_ns

namespace system_ns {
thread_local ElapsedCounter wait_clock;
thread_local uint32_t wait_expected = 0;
thread_local SceneTimeline init_clock;
thread_local SceneTimeline::Event init_cue;
IH(wait_step, WHEN(!frame.active, c.step32(++mem(P().lifecycle_wait_age))));
IH(counter, using F = target::CounterForm; with_site(c, P().system_counters, [&](size_t idx) {
       const auto& it = P().system_counters[idx];
       const uintptr_t bases[]{0, c.rdi, c.rbx, c.r13, c.r14}, base = bases[size_t(it.base)];
       const bool glob = it.base == target::CounterBase::Global;
       auto& val = glob ? mem(it.value) : fld(base, it.value);
       const auto f = it.form;
       const uint32_t old =
           (f == F::IncEax || f == F::IncEaxSetEbx || f == F::IncEaxCmpEsi2 || f == F::DecEax) ? uint32_t(c.rax)
           : (f == F::IncEcx || f == F::IncEcxStoreR8 || f == F::IncEcxCmp60 || f == F::LeaEaxEcx || f == F::DecEaxEcx)
               ? uint32_t(c.rcx)
           : f == F::LeaEaxEdx                                           ? uint32_t(c.rdx)
           : (f == F::IncR8 || f == F::IncR8LoadRdx || f == F::LeaEaxR8) ? uint32_t(c.r8)
                                                                         : val;
       const bool down = f == F::DecEax || f == F::DecEaxEcx;
       if (!frame.active)
           val = down ? old - 1 : old + 1;
       else {
           auto& clk = sys_clocks[&val];
           const auto id = it.identity ? (glob ? mem(it.identity) : fld(base, it.identity)) : 0;
           const auto amt = clk.advance(old, id, frame.serial, frame.elapsed) +
                            (clk.restarted(old, id, frame.serial) && !down ? 1 : 0);
           clk.finish(val = down ? old - std::min(old, amt)
                                 : uint32_t(std::min<int64_t>(INT32_MAX, int64_t(int32_t(old)) + amt)));
       }
       WHEN(f == F::IncEcxStoreR8, mem(it.auxiliary) = uint32_t(c.r8));
       WHEN(f == F::IncR8LoadRdx, c.rdx = uint64_t(int64_t(int32_t(mem(it.auxiliary)))));
       WHEN(f == F::IncEaxSetEbx, c.rbx = 1);
       if (f == F::IncEcx || f == F::IncEcxStoreR8 || f == F::IncEcxCmp60)
           c.rcx = val;
       else if (f == F::IncR8 || f == F::IncR8LoadRdx)
           c.r8 = val;
       else if (f == F::IncEax || f == F::IncEaxSetEbx || f == F::IncEaxCmpEsi2 || f == F::DecEax ||
                f == F::DecEaxEcx || f == F::LeaEaxEcx || f == F::LeaEaxEdx || f == F::LeaEaxR8)
           c.rax = val;
       if (f == F::LeaEaxEcx || f == F::LeaEaxEdx || f == F::LeaEaxR8)
           WHEN(frame.active, (f == F::LeaEaxEcx ? c.rcx : f == F::LeaEaxEdx ? c.rdx : c.r8) = val - 1);
       else if (f == F::IncEcxCmp60)
           c.cmp32(val, 60);
       else if (f == F::IncEaxCmpEsi2)
           c.cmp32(uint32_t(c.rsi), 2);
       else if (f == F::IncMemoryCmp)
           c.cmp32(val, uint32_t(it.auxiliary));
       else if (f != F::DecEaxEcx) {
           c.step32(val, down);
           WHEN(f == F::IncMemoryLoadEax, c.rax = fld(base, it.auxiliary));
           WHEN(f == F::IncMemoryRestoreRbp, c.rbp = fld<uint64_t>(c.native_rsp(), it.auxiliary));
           WHEN(f == F::IncMemoryCall, c.rax = reinterpret_cast<uint64_t(__fastcall*)()>(at(it.auxiliary))());
       }
   }));
} // namespace system_ns

struct TutorialTimer {
    ElapsedNativeCounter remaining_clock;
    ElapsedCounter position_clock;
    uint32_t previous = 0, current = 0, position_expected = 0;
    bool first = false;
    FN(double step_rem(uint32_t& rem, uint32_t st, double& from),
       first = remaining_clock.restarted(rem, st, frame.serial);
       previous = rem;
       const double dt = !first && remaining_clock.clock.seen != frame.serial ? valid_elapsed(frame.elapsed) : 0;
       from = double(rem) - remaining_clock.clock.phase;
       remaining_clock.finish(current = rem -=
                              std::min(rem, remaining_clock.advance(rem, st, frame.serial, frame.elapsed)));
       return dt)
    FN(uint32_t step_pos(uint32_t& pos, double run), WHEN(pos != position_expected, position_clock.reset(frame.serial));
       return position_expected = pos = uint32_t(
                  std::min<uint64_t>(INT32_MAX, uint64_t(pos) + position_clock.advance(frame.serial, run, 300, false))))
    FN(void cue_cmp(Ctx& c, uint32_t lhs, uint32_t t) const, c.cmp32(lhs, t);
       WHEN(frame.active,
            c.flags = (c.flags & ~64ULL) | (((first && current == t) || (previous > t && current <= t)) ? 64 : 0)))
};

namespace tutorial_ns {
thread_local TutorialTimer tm;
thread_local uint32_t practice_previous = 0, practice_current = 0;
thread_local uint64_t practice_epoch = 0;
struct PracticeCue {
    uint64_t epoch = 0;
    uint32_t note = 0;
    bool fired = false;
};
thread_local FlatMap<uintptr_t, PracticeCue> practice_cues;
IH(cue, with_site(c, P().tutorial_events,
                  [&](size_t i) { tm.cue_cmp(c, mem(P().tutorial_remaining), P().tutorial_events[i].tick); }));
IH(countdown, const auto& p = P(); with_site(c, p.tutorial_countdowns, [&](size_t i) {
       const uintptr_t ptr =
           i == 2 ? reinterpret_cast<uintptr_t>(at(p.tutorial_input_delay))
                  : (i == 0 ? c.rbx : (i == 1 || i == 5 ? c.rdi : c.r14)) + p.tutorial_countdown_offsets[i];
       uint32_t old = 0;
       memcpy(&old, reinterpret_cast<void*>(ptr), 4), old = (i != 3 && i != 5) ? uint32_t(c.rax) : old;
       auto& clk = tut_clocks[reinterpret_cast<void*>(ptr)];
       const uint32_t amt = frame.active ? clk.advance(old, 0, frame.serial, frame.elapsed) : 1;
       const uint32_t val = int32_t(old) <= 0 ? old - 1 : old - std::min(old, amt);
       memcpy(reinterpret_cast<void*>(ptr), &val, 4);
       WHEN(frame.active, clk.finish(val)), c.step32(val, true);
       i == 3   ? (void)(c.rax = fld(c.r14, p.tutorial_next_effect_distance))
       : i == 5 ? (void)(c.rdi += 4)
                : (void)(c.rax = val, WHEN(i == 4, c.rcx = 180));
   }));
} // namespace tutorial_ns

namespace dm_tutorial_ns {
thread_local TutorialTimer tm;
thread_local ElapsedNativeCounter phase_clock, gauge_clock;
thread_local uint32_t entry_state = 0;
FN(uint32_t countdown(uint32_t& val, uint32_t sup), auto& clk = dm_delays[&val];
   val = sup - std::min(sup, frame.active ? clk.advance(sup, 0, frame.serial, frame.elapsed) : 1U);
   WHEN(frame.active, clk.finish(val)); return val)
IH(event, with_site(c, P().dm_tutorial_events,
                    [&](size_t i) { tm.cue_cmp(c, uint32_t(c.rax), P().dm_tutorial_events[i].tick); }));
IH(
    period, c.cmp32(uint32_t(c.rcx), 1); auto thr = [](uint32_t x) { return x >= 1 ? (uint64_t(x) - 1) / 12 + 1 : 0; };
    const bool due = frame.active
                         ? ((tm.first && tm.current % 12 == 1) ||
                            (tm.previous > tm.current && thr(tm.previous - 1) > thr(tm.current ? tm.current - 1 : 0)))
                         : uint32_t(c.rcx) == 1;
    WHEN(frame.active, c.flags = (c.flags & ~64ULL) | (due ? 64 : 0)); WHEN(!due, jmp(c, P().dm_tutorial_input_next)));
IH(delay, const auto va = resolve_site(c, P().dm_tutorial_delays) == 0 ? P().dm_tutorial_input_delay
                                                                       : P().dm_tutorial_feedback_delay;
   c.step32(uint32_t(c.rax = countdown(mem(va), uint32_t(c.rax))), true));
IH(demo, if (frame.active) return jmp(c, P().dm_tutorial_input_next);
   const size_t idx = resolve_site(c, P().dm_tutorial_demo);
   idx == 0   ? c.cmp32(uint32_t(c.rax = uint32_t(c.rax) + 16), uint32_t(c.r15))
   : idx == 1 ? (c.rax = uint32_t(c.rbx), c.cmp32(uint32_t(c.rcx = uint32_t(c.rcx) - 32), 0))
              : (void)(mem(P().dm_tutorial_gauge_target) = uint32_t(c.rax = uint32_t(c.rax) + 32)));
} // namespace dm_tutorial_ns

thread_local SceneTimeline sum_timeline, arena_timeline;
thread_local SceneTimeline::Event sum_reveal, arena_reveal;
IH(sum_period,
   c.cmp32(uint32_t(c.rax = frame.active ? (sum_timeline.periods(4, 4) ? 0 : 1) : (uint32_t(c.rax) & 0x80000003U)), 0));

namespace mini_ns {
namespace M = target::layout::mini;
FN(float cst(uintptr_t va), return *static_cast<float*>(at(va)))
FN(void copy_sc(Ctx& c, unsigned d, unsigned s, float x), WHEN(d != s, memcpy(c.ymm(d), c.ymm(s), 16));
   memcpy(c.ymm(d), &x, 4); memset(c.ymm(d) + 16, 0, 16))
struct Clock {
    uint64_t serial = 0;
    uint32_t expected = 0, identity = 0;
    double time = 0, previous = 0, dt = 0;
    bool initialized = false;
    FN(uint32_t begin(uint32_t nat, uint32_t st = 0), if (!frame.active) return previous = nat, dt = 1, time = nat + 1.,
       nat + 1;
       const bool fresh = !initialized || expected != nat || identity != st || serial + 1 < frame.serial;
       WHEN(fresh, time = nat); previous = time;
       dt = (!fresh && serial != frame.serial) ? valid_elapsed(frame.elapsed) * 60 : 0;
       time = std::min(double(INT32_MAX), time + dt);
       WHEN(std::abs(time - std::round(time)) < 1e-8, time = std::round(time)); serial = frame.serial; identity = st;
       initialized = true; return uint32_t(std::floor(time + 1e-8)))
};
struct Delta {
    uint64_t serial = 0;
    uint32_t identity = 0;
    double dt = 0;
    FN(double begin(uint32_t st),
       dt = !frame.active
                ? 1
                : (serial && serial + 1 == frame.serial && identity == st ? valid_elapsed(frame.elapsed) * 60 : 0);
       serial = frame.serial; identity = st; return dt)
};
thread_local FlatMap<uintptr_t, Clock> clocks;
thread_local FlatMap<uintptr_t, Delta> motions;
thread_local FlatMap<uintptr_t, float> player_positions;

FN(void atlas(uintptr_t base, ptrdiff_t toff, ptrdiff_t soff, unsigned per, unsigned cnt, bool fin = false,
              ptrdiff_t aoff = 0),
   auto& tile = fld(base, toff), &stp = fld(base, soff);
   auto& clk = clocks[base + toff]; auto t = clk.begin(tile * per + stp);
   (fin && t >= per * cnt) ? (void)(tile = stp = 0, fld<uint8_t>(base, aoff) = 0, clk.initialized = false)
                           : (void)(t %= per * cnt, tile = t / per, stp = t % per,
                                    clk.time = std::fmod(clk.time, double(per* cnt)), clk.expected = t))
FN(void gravity(uintptr_t b, double dt, float acc, float lim), auto& v = fld<float>(b, M::player_vy),
   &y = fld<float>(b, M::player_y);
   y = float(std::min(double(lim), y + v * dt + acc * dt * (dt + 1) * .5)); v = float(v + acc * dt))
FN(
    double oscillator(float& vel, float& acc, double dt, double bnd),
    const double v = std::clamp(double(vel), -bnd, bnd), a = std::abs(double(acc)), per = 4 * bnd,
    ph = acc >= 0 ? v + bnd : 3 * bnd - v;
    auto prim =
        [&](double x) {
            return (x = std::fmod(x, per)) <= 2 * bnd ? x * x * .5 - bnd * x : 3 * bnd * x - x * x * .5 - 4 * bnd * bnd;
        };
    const double end = a == 0 ? 0 : std::fmod(ph + a * dt, per), nx = end < 2 * bnd ? end - bnd : 3 * bnd - end;
    return a == 0 ? v * dt
                  : (vel = float(nx), acc = float(end < 2 * bnd ? a : -a),
                     (prim(ph + a * dt) - prim(ph)) / a + .5 * (nx - v)))
template <unsigned Dst>
FN(void particle_lin(Ctx& c),
   copy_sc(c, Dst, 0,
           float(get_ymm(c, 0) - cst(P().mini_particle_speed) * motions[c.rcx].begin(fld(c.rcx, M::particle_state)))))
template <bool Turns>
FN(
    void particle_turn(Ctx& c), const auto& p = P(); const auto b = c.rcx;
    double dt = motions[b].begin(fld(b, M::particle_state));
    auto& x = fld<float>(b, M::particle_x), &y = fld<float>(b, M::particle_y);
    auto& vx = fld<float>(b, M::particle_vx), &vy = fld<float>(b, M::particle_vy); if constexpr (Turns) {
        auto& nat = fld(b, M::particle_age);
        auto& clk = clocks[b + M::particle_age];
        clk.expected = nat = clk.begin(nat), motions[b].dt = dt = clk.dt;
        if (clk.previous < 20 && clk.time >= 20) {
            const double bef = 20 - clk.previous;
            x -= float(vx * bef), y -= float(vy * bef), dt -= bef;
            vx = (x - cst(p.mini_particle_target)) / cst(p.mini_particle_divisor);
            vy = (y - fld<float>(c.rdx, M::player_x)) / cst(p.mini_particle_divisor);
        }
    } x -= float(vx * dt);
    y -= float(vy * dt); copy_sc(c, 3, 0, x); copy_sc(c, Turns ? 7 : 4, 0, y);
    jmp(c, Turns ? p.mini_particle3_next : p.mini_particle2_next))
} // namespace mini_ns

IH(arena_step, with_site(c, P().arena_steps, [&](size_t idx) {
       auto& age = mem(P().arena_age);
       age = tl_begin(arena_timeline, age, mem(P().arena_state));
       WHEN(P().arena_step_eax[idx], c.rax = age), c.step32(age);
   }));
FN(uint32_t arena_cd(uint32_t& val, bool sgn), auto& clk = arena_clocks[&val];
   const auto amt = frame.active ? clk.advance(val, 0, frame.serial, frame.elapsed) : 1;
   clk.finish(val = sgn ? uint32_t(std::max<int64_t>(-1, int64_t(int32_t(val)) - amt)) : val - std::min(val, amt));
   return val)
IH(frame_event, with_site(c, P().frame_events, [&](size_t idx) {
       const auto& ev = P().frame_events[idx];
       const uint64_t regs[]{c.rax, c.rsi, c.rdi, c.r14};
       const int32_t lbl = int32_t(regs[size_t(ev.label)]);
       const bool due = animation_event(*static_cast<void**>(at(ev.object)), lbl, ev.site.address);
       c.cmp32(uint32_t(c.rbp), uint32_t(lbl));
       if (!due)
           return jmp(c, ev.no);
       WHEN(ev.tail == target::FrameEventTail::StackRbx, fld(c.native_rsp(), ev.stack_offset) = uint32_t(c.rbx));
       WHEN(ev.tail == target::FrameEventTail::ZeroR8, (c.r8 = 0, c.cmp32(0, 0)));
       WHEN(ev.tail == target::FrameEventTail::Call, c.rax = reinterpret_cast<uint64_t(__fastcall*)()>(at(ev.call))());
   }));
IH(selection_ready, const auto& p = P(); const auto cur = uint32_t(c.rcx); auto* clip = reinterpret_cast<void*>(c.rdi);
   auto lbl = reinterpret_cast<uint8_t(__fastcall*)(void*, uint32_t*, const char*)>(
       (*reinterpret_cast<void***>(clip))[L::selection::clip_label_slot]);
   uint32_t b = 0, e = 0;
   c.cmp32((cur && lbl(clip, &b, p.selection_idle_label) && lbl(clip, &e, p.selection_move_label) && b < e)
               ? ((cur >= b && cur < e) ? p.selection_ready_frame : ~p.selection_ready_frame)
               : cur,
           p.selection_ready_frame));
IH(selection_cue, const auto& p = P(); c.cmp32(uint32_t(c.rcx), uint32_t(c.rsi));
   animation_event(*static_cast<void**>(at(p.selection_frame_object)), int32_t(c.rsi), p.selection_frame_cue.address)
       ? (void)(c.rdx = p.selection_frame_sound)
       : jmp(c, p.selection_frame_no));

namespace anim_ns {
void(__fastcall* original_update)(void*), (__fastcall * original_draw)(void*);
int64_t(__fastcall* original_sample)(void*);
char(__fastcall* original_sprite)(void*);
int64_t(__fastcall* original_gameplay)(unsigned char);
using Pose = std::array<float, L::pose_floats>;
struct Root {
    AnimationClock clock;
    void* track = nullptr;
    int16_t expected = 0;
    bool initialized = false;
};
struct Sample {
    void *owner = nullptr, *track = nullptr, *asset = nullptr;
    uint64_t serial = 0, eval_serial = 0;
    int16_t frame = 0, expected = 0;
    bool continuous = false;
    Pose pose{}, curr_pose{}, next_pose{};
};
struct Sprite {
    AnimationClock clock;
    void* object = nullptr;
    int counter = 0;
    bool active = false;
};
struct FrameHistory {
    struct Range {
        int first = 0, last = 0;
        uint64_t stamp = 0;
    };
    struct Consumer {
        uintptr_t id = 0;
        uint64_t stamp = 0;
    };
    uint64_t serial = 0, sequence = 0;
    int last = -1;
    void *track = nullptr, *asset = nullptr;
    std::array<Range, 8> inline_ranges{};
    uint32_t range_count = 0, consumed_count = 0;
    std::vector<Range> extra_ranges;
    std::array<Consumer, 4> inline_consumed{};
    FlatMap<uintptr_t, uint64_t> extra_consumed;
};
struct {
    bool active = false;
    unsigned depth = 0;
    void* owner = nullptr;
    FlatMap<void*, Root> roots;
    FlatMap<void*, Sample> samples;
    FlatMap<void*, Sprite> sprites;
    FlatMap<void*, FrameHistory> history;
    AnimationClock gameplay;
    uint64_t updates = 0, holds = 0, interpolated = 0, sprite_updates = 0;
} thread_local state;

FN(
    void record_frame(void* obj, int bef), auto& h = state.history[obj]; const auto frm = fld<int16_t>(obj, L::frame);
    auto* trk = fld<void*>(obj, L::track), *ast = fld<void*>(obj, L::asset);
    const bool repl = h.track != trk || h.asset != ast;
    WHEN(h.serial != frame.serial || repl, (h.range_count = 0, h.extra_ranges.clear(), h.serial = frame.serial));
    if (!h.sequence || h.last != frm || bef != frm || repl) {
        h.track = trk, h.asset = ast, h.last = frm;
        auto* bk = h.extra_ranges.empty() ? (h.range_count ? &h.inline_ranges[h.range_count - 1] : nullptr)
                                          : &h.extra_ranges.back();
        const auto seq = ++h.sequence;
        (bk && bk->last + 1 == frm)                ? (void)(bk->last = frm)
        : (h.range_count < h.inline_ranges.size()) ? (void)(h.inline_ranges[h.range_count++] = {frm, frm, seq})
                                                   : h.extra_ranges.push_back({frm, frm, seq});
    })
HK(
    sample, (void* obj)->int64_t, const int16_t frm = fld<int16_t>(obj, L::frame);
    const auto res = original_sample(obj); if (state.active && state.depth) {
        auto& s = state.samples[obj];
        auto *trk = fld<void*>(obj, L::track), *ast = fld<void*>(obj, L::asset);
        s.continuous =
            s.serial && s.owner == state.owner && s.track == trk && s.asset == ast && int(frm) == int(s.frame) + 1;
        s.owner = state.owner, s.track = trk, s.asset = ast, s.serial = frame.serial, s.eval_serial = 0, s.frame = frm;
        memcpy(s.pose.data(), obj, sizeof(s.pose));
    } return res);
FN(void update_once(void* obj), const int bef = fld<int16_t>(obj, L::frame); original_update(obj);
   record_frame(obj, bef); auto* s = state.samples.find_ptr(obj);
   WHEN(s && s->serial == frame.serial, s->expected = fld<int16_t>(obj, L::frame)))
HK(update, (void* obj), if (!obj || !state.active) return original_update(obj);
   if (state.depth) return update_once(obj); auto& root = state.roots[obj]; auto* trk = fld<void*>(obj, L::track);
   const unsigned ticks = root.clock.advance(frame.serial, frame.elapsed,
                                             !root.initialized || root.track != trk ||
                                                 fld<int16_t>(obj, L::frame) != root.expected ||
                                                 !fld<uint16_t>(obj, L::active));
   root.initialized = true; root.track = trk; if (!ticks) return (void)++state.holds; state.owner = obj; ++state.depth;
   for (unsigned i = 0; i < ticks && (update_once(obj), ++state.updates, fld<uint16_t>(obj, L::active) == 1); ++i);
   --state.depth; state.owner = nullptr; root.expected = fld<int16_t>(obj, L::frame));
FN(bool can_interpolate(void* obj, const Sample& s), auto* tex = fld<void*>(obj, L::texture);
   auto* tl = s.track ? fld<void*>(s.track, L::track_timeline) : nullptr;
   return s.continuous && s.track == fld<void*>(obj, L::track) && s.asset == fld<void*>(obj, L::asset) &&
          s.expected == fld<int16_t>(obj, L::frame) && fld<uint16_t>(obj, L::active) == 1 &&
          (fld<uint8_t>(obj, L::transform_flags) & 8) && !(fld<uint8_t>(obj, L::playback_flags) & 2) && s.frame >= 0 &&
          s.frame < INT16_MAX && !memcmp(s.pose.data(), obj, sizeof(s.pose)) &&
          (fld<uint16_t>(obj, L::kind) != 0 ||
           (tex && fld<uint16_t>(tex, L::texture_ready) && !(fld<uint8_t>(obj, L::playback_flags) & 0x10))) &&
          (!tl || (s.frame + 1 < fld<int16_t>(tl, L::timeline_end) &&
                   (fld<uint16_t>(obj, L::kind) != 1 || fld<uint16_t>(tl, L::timeline_scale) == 4096))))
HK(
    draw, (void* obj),
    auto* sp = (state.active && config.animation_timing == 2) ? state.samples.find_ptr(obj) : nullptr;
    const auto* own = (sp && can_interpolate(obj, *sp)) ? state.roots.find_ptr(sp->owner) : nullptr;
    if (!own || own->clock.seen != frame.serial || own->clock.phase <= 0) return original_draw(obj);
    if (sp->eval_serial != sp->serial) {
        alignas(16) unsigned char scr[L::animation_size];
        auto eval = [&](int16_t f, Pose& dst) {
            memcpy(scr, obj, sizeof(scr)), fld<int16_t>(scr, L::frame) = f, original_sample(scr),
                                                             memcpy(dst.data(), scr, sizeof(dst));
        };
        eval(sp->frame, sp->curr_pose), eval(sp->frame + 1, sp->next_pose), sp->eval_serial = sp->serial;
    } const Pose base = sp->pose,
    cur = sp->curr_pose, nx = sp->next_pose;
    Pose app = base; const float ph = float(own->clock.phase);
    for (size_t i = 0; i < app.size(); ++i) app[i] = i != L::pose_unknown_index ? cur[i] + (nx[i] - cur[i]) * ph
                                                                                : app[i];
    memcpy(obj, app.data(), sizeof(app)); ++state.interpolated; original_draw(obj);
    for (size_t i = 0; i < app.size(); ++i)
        WHEN(!memcmp(static_cast<unsigned char*>(obj) + i * 4, &app[i], 4), fld<float>(obj, i * 4) = base[i]));
HK(gameplay, (unsigned char mode)->int64_t, if (!state.active) return original_gameplay(mode);
   const unsigned ticks = state.gameplay.advance(frame.serial, frame.elapsed); std::array<int*, L::dm_lanes * 2> ctrs{};
   std::array<int, L::dm_lanes * 2> bef{};
   const bool drums = **static_cast<unsigned char**>(at(P().game_mode_pointer)) == 0;
   for (size_t i = 0; drums && i < L::dm_lanes; ++i)
       ctrs[i] = static_cast<int*>(at(P().dm_effects + i * L::dm_effect_stride)),
   ctrs[i + L::dm_lanes] = static_cast<int*>(at(P().dm_judgments + i * 4)), bef[i] = *ctrs[i],
   bef[i + L::dm_lanes] = *ctrs[i + L::dm_lanes];
   const auto res = original_gameplay(mode); for (size_t i = 0; drums && ticks != 1 && i < ctrs.size(); ++i)
       WHEN(bef[i] >= 1 && bef[i] <= 8 && *ctrs[i] == effect_counter(bef[i], 1),
            *ctrs[i] = effect_counter(bef[i], ticks));
   return res);
FN(
    void skip_sprite_ticks(void* rec, unsigned ticks),
    if (!ticks || !fld<void*>(rec, L::sprite_object) || !fld<uint8_t>(rec, L::sprite_active)) return;
    auto& ctr = fld<int32_t>(rec, L::sprite_frame); const auto dly = fld<int32_t>(rec, L::sprite_step);
    auto& sub = fld<uint8_t>(rec, L::sprite_subframe), &cell = fld<uint8_t>(rec, L::sprite_cell);
    const unsigned per = std::max(1U, unsigned(fld<uint8_t>(rec, L::sprite_limit0))),
    lim = fld<uint8_t>(rec, L::sprite_limit1);
    const uint64_t steps = sprite_steps(ctr, ticks, dly); bool exp = false;
    if (sub < per && cell < lim) {
        const auto ph = sub + steps;
        WHEN(!(exp = steps >= (lim - cell) * per - sub), (sub = uint8_t(ph % per), cell = uint8_t(cell + ph / per)));
    } else {
        const auto rper = fld<uint8_t>(rec, L::sprite_limit0);
        for (uint64_t i = 0; i < steps && !exp; ++i)
            WHEN((sub = uint8_t(sub + 1)) >= rper, (sub = 0, cell = uint8_t(cell + 1))), exp = cell >= lim;
    } exp
        ? (void)(sub = uint8_t(per - 1), cell = uint8_t(lim ? lim - 1 : 0), ctr = int32_t(uint32_t(dly) - 1))
        : (void)(ctr = int32_t(uint32_t(ctr) + ticks)))
} // namespace anim_ns
} // namespace

FN(
    extern "C" char __fastcall gd_sprite_update(void* rec), using namespace anim_ns;
    if (!state.active || !fld<void*>(rec, L::sprite_object) || !fld<uint8_t>(rec, L::sprite_active)) {
        WHEN(state.active, state.sprites.erase(rec));
        return original_sprite(rec);
    } auto& s = state.sprites[rec];
    auto* obj = fld<void*>(rec, L::sprite_object);
    const unsigned ticks = s.clock.advance(frame.serial, frame.elapsed,
                                           !s.active || s.object != obj || fld<int>(rec, L::sprite_frame) < s.counter);
    s.object = obj;
    const char res = ticks ? (skip_sprite_ticks(rec, ticks - 1), ++state.sprite_updates, original_sprite(rec)) : 0;
    s.counter = fld<int>(rec, L::sprite_frame); s.active = fld<uint8_t>(rec, L::sprite_active) != 0; return res)
extern "C" char gd_sprite_shim(void* rec);

FN(std::vector<InlineHook> animation_inline_hooks(), std::vector<InlineHook> h;
   B(P().sprite_inline,
     [](Ctx& c) {
         const bool dm = resolve_site(c, P().sprite_inline) == 0;
         c.rax = (c.rax & ~255ULL) | uint8_t(gd_sprite_update(dm ? reinterpret_cast<void*>(c.r8 - L::sprite_cell)
                                                                 : at(P().gf_sprite_records)));
         jmp(c, dm ? P().dm_sprite_next : P().gf_sprite_next);
     });
   B(P().frame_queries,
     [](Ctx& c) {
         with_site(c, P().frame_queries, [&](size_t idx) {
             const auto& q = P().frame_queries[idx];
             const bool rrsi = q.form == target::FrameQueryForm::RestoreRsi,
                        ind = q.form == target::FrameQueryForm::IndirectLabel;
             void* obj = reinterpret_cast<void*>(rrsi ? c.rdi : ind ? c.rax : c.rbx);
             const uint32_t lhs = uint32_t(ind ? c.rcx : c.rax), rhs = rrsi  ? uint32_t(c.rsi)
                                                                       : ind ? fld(c.r13, q.label_offset)
                                                                             : uint32_t(c.rcx);
             const bool due = animation_predicate(obj, int32_t(rrsi ? lhs : rhs), q.site.address);
             c.cmp32(lhs, rhs), c.flags = (c.flags & ~64ULL) | (due ? 64 : 0);
             rrsi ? (void)(c.rsi = fld<uint64_t>(c.native_rsp(), q.restore_rsi)) : WHEN(!due, jmp(c, q.no));
         });
     });
   return h)
FN(bool animation_event(void* obj, int frm, uintptr_t consumer), using namespace anim_ns;
   if (!state.active || !obj || frm < 0) return obj ? fld<int16_t>(obj, L::frame) == frm : frm == -1;
   record_frame(obj, fld<int16_t>(obj, L::frame)); auto& h = state.history[obj];
   uint64_t latest = h.last == frm ? h.sequence : 0; for (uint32_t i = 0; i < h.range_count; ++i)
       WHEN(frm >= h.inline_ranges[i].first && frm <= h.inline_ranges[i].last,
            latest = std::max(latest, h.inline_ranges[i].stamp + uint64_t(frm - h.inline_ranges[i].first)));
   for (const auto& r : h.extra_ranges)
       WHEN(frm >= r.first && frm <= r.last, latest = std::max(latest, r.stamp + uint64_t(frm - r.first)));
   uint64_t* cons = nullptr; for (uint32_t i = 0; i < h.consumed_count && !cons; ++i)
                                 cons = h.inline_consumed[i].id == consumer ? &h.inline_consumed[i].stamp : nullptr;
   auto& c = cons ? *cons
             : h.consumed_count < h.inline_consumed.size()
                 ? (h.inline_consumed[h.consumed_count] = {consumer, 0}, h.inline_consumed[h.consumed_count++].stamp)
                 : h.extra_consumed[consumer];
   return latest > c && (c = latest, true))
FN(bool animation_predicate(void* obj, int frm, uintptr_t consumer),
   const bool at_lbl = obj ? fld<int16_t>(obj, L::frame) == frm : frm == -1;
   return animation_event(obj, frm, consumer) || at_lbl)
FN(
    void begin_animation_frame(), using namespace anim_ns;
    state.active = frame.active && config.refresh > 60 && config.animation_timing != 0;
    if (state.active && frame.serial % 600 == 0) {
        auto stale = [](uint64_t seen) { return frame.serial - seen > 120; };
        erase_if(state.roots, [&](const auto& p) { return stale(p.second.clock.seen); }),
            erase_if(state.samples, [&](const auto& p) { return stale(p.second.serial); }),
            erase_if(state.sprites, [&](const auto& p) { return stale(p.second.clock.seen); }),
            erase_if(state.history, [&](const auto& p) { return stale(p.second.serial); });
    })
FN(void end_animation_frame(), anim_ns::state.active = false)
FN(void report_animations(), using namespace anim_ns;
   WHEN(config.refresh > 60 && config.animation_timing,
        (log("Animations: native ticks %llu, held updates %llu, interpolated draws %llu, sprite ticks %llu",
             state.updates, state.holds, state.interpolated, state.sprite_updates),
         state.updates = state.holds = state.interpolated = state.sprite_updates = 0)))
FN(std::vector<DiagnosticHook> animation_hooks(), using namespace anim_ns;
   return {hk(P().animation_update, update, &original_update), hk(P().animation_sample, sample, &original_sample),
           hk(P().animation_draw, draw, &original_draw), hk(P().sprite_update, gd_sprite_shim, &original_sprite),
           hk(P().gameplay_visual, gameplay, &original_gameplay)})

FN(const SceneFrame& scene_frame(), return frame)
FN(void begin_scene_frame(uint64_t serial, double elapsed), frame = {true, serial, valid_elapsed(elapsed)})
FN(void end_scene_frame(), frame.active = false)
FN(void track_scene_controller(void* ctrl), if (!frame.active || !ctrl) return; auto& s = controller_clocks[ctrl];
   const auto tbl = fld<uintptr_t>(ctrl, L::controller_table);
   const auto idx = fld(ctrl, L::controller_index), ph = fld(ctrl, L::controller_phase),
   upd = fld(ctrl, L::controller_update_age), drw = fld(ctrl, L::controller_draw_age);
   WHEN(!s.clock.seen || s.clock.seen + 1 < frame.serial || tbl != s.table || idx != s.index || ph != s.phase ||
            upd < s.update || drw < s.draw,
        (s.ticks = 0, s.clock.reset(frame.serial)));
   s.table = tbl; s.index = idx; s.phase = ph; s.update = upd; s.draw = drw;
   s.ticks += s.clock.advance(frame.serial, frame.elapsed, 60, false))
std::array<uint32_t, 3> shared_counter_snapshot() {
    return {mem(P().session_age), mem(P().report_age), mem(P().color_phase)};
}
FN(void finish_shared_counters(const std::array<uint32_t, 3>& bef),
   const uintptr_t vas[]{P().session_age, P().report_age, P().color_phase};
   for (size_t i = 0; frame.active && i < 3; ++i) shared[i].reconcile(bef[i], mem(vas[i])))

FN(std::vector<DiagnosticHook> timer_hooks(), const auto& p = P();
   return {hk(p.menu_update0, timers_ns::update_slot<0>, &timers_ns::originals[0]),
           hk(p.menu_update1, timers_ns::update_slot<1>, &timers_ns::originals[1]),
           hk(p.menu_update2, timers_ns::update_slot<2>, &timers_ns::originals[2]),
           hk(p.menu_set, timers_ns::set_timer, &timers_ns::original_set),
           hk(p.menu_clear, timers_ns::clear_timer, &timers_ns::original_clear),
           hk(p.play_timer, timers_ns::play_timer, &timers_ns::original_play)})
FN(std::vector<InlineHook> timer_inline_hooks(),
   std::vector<InlineHook> h{{&P().entry_warning, timers_ns::entry_warning}};
   B(P().entry_steps, timers_ns::entry_step); B(P().entry_displays, timers_ns::entry_display); return h)
FN(std::vector<DiagnosticHook> scene_timing_hooks(), const auto& p = P();
   return {hk(p.song_start, song_start, &original_song_start), hk(p.lights, light, &original_light),
           hk(p.bookkeeping, bookkeeping, &original_bookkeeping), hk(p.light_pattern, pattern, &original_pattern),
           hk(p.lobby_update, lobby, &original_lobby), hk(p.match_update, match_update, &original_match),
           hk(p.tally_update, tally, &original_tally), hk(p.option_repeat, option_repeat, &original_repeat),
           hk(p.secondary_update, secondary, &original_secondary)})
FN(std::vector<const target::Patch*> scene_timing_patches(),
   std::vector<const target::Patch*> r{&P().song_delay_increment, &P().bookkeeping_cadence};
   for (const auto& pt : P().network_steps) r.push_back(&pt); return r)
FN(std::vector<InlineHook> result_inline_hooks(), using namespace result_ns; const auto& p = P();
   std::vector<InlineHook> h;
   H(p.result_begin, const auto st = mem(P().result_state);
     WHEN(frame.active, (mem(P().result_age) = tl_begin(result_clock, mem(P().result_age), st),
                         mem(P().result_color) = tl_begin(color_clock, mem(P().result_color))));
     c.rax = uint64_t(int64_t(int32_t(st))));
   H(p.result_end, active() ? sync() : (void)(++mem(P().result_color), ++mem(P().result_age)));
   H(p.result_sound_step, c.cmp32(uint32_t(c.rax = step_down(res_clocks, fld(c.rbx), active())), 0));
   H(p.result_panel_queue, auto& left = fld(c.rbx); const uint32_t old = uint32_t(c.rax);
     frame.active ? (res_clocks[&left].finish(left = old - std::min(old, res_clocks[&left].advance(old, 0, frame.serial,
                                                                                                   frame.elapsed))),
                     c.rax = left)
                  : (c.rax = left = old - uint32_t(c.r14));
     c.cmp32(uint32_t(c.rax), 0));
   H(p.battle_begin,
     WHEN(frame.active, mem(P().battle_age) = tl_begin(battle_clock, mem(P().battle_age), mem(P().battle_state)));
     c.cmp32(uint32_t(c.rdi), 11); jmp(c, uint32_t(c.rdi) <= 11 ? P().battle_dispatch : P().battle_dispatch_default));
   H(p.battle_step, WHEN(!b_active(), c.r8 = uint32_t(c.r8) + 1); mem(P().battle_age) = uint32_t(c.r8));
   H(p.battle_end, WHEN(b_active(), b_sync()); c.rcx = mem(P().battle_scores + L::battle_score_value));
   H(p.battle_cue_sequence, constexpr uint32_t pts[]{8, 21, 34, 47, 78}; const auto age = mem(P().battle_age);
     bool due = false; WHEN(b_active(), b_sync());
     for (size_t i = 0; i < 5; ++i)
         due = (b_active() ? battle_clock.event(battle_sequence[i], pts[i]) : pts[i] == age) || due;
     jmp(c, due ? P().battle_cue_yes : P().battle_cue_no));
   H(p.battle_roulette, const auto& p = P();
     if (!b_active()) return jmp(c, (c.r14 & c.r9 & 0xff) ? p.battle_roulette_no : p.battle_roulette_yes); b_sync();
     const auto steps = battle_clock.periods(32, 2); if (!steps) return jmp(c, p.battle_roulette_no);
     const auto goal = mem<int32_t>(p.battle_roulette_goal), start = mem<int32_t>(p.battle_roulette_start);
     auto& val = mem<int32_t>(p.battle_roulette_value);
     const int64_t diff = int64_t(goal) - start,
     stp = diff > 0 ? std::max<int64_t>(diff / 30, 1) : std::min<int64_t>(diff / 30, -1);
     val = diff > 0   ? int32_t(std::min(int64_t(goal), int64_t(val) + stp * steps))
           : diff < 0 ? int32_t(std::max(int64_t(goal), int64_t(val) + stp * steps))
                      : val;
     c.r8 = uint32_t(goal); c.r10 = uint32_t(start); jmp(c, p.battle_roulette_after));
   H(
       p.battle_awards, const auto& p = P(); if (!b_active()) return c.cmp32(uint32_t(c.r8), 60),
                                             jmp(c, int32_t(c.r8) > 60 ? p.battle_awards_stock : p.battle_awards_next);
       b_sync(); const auto steps = battle_clock.periods(79, 20);
       const auto off = mem(p.battle_player) * L::battle_player_stride; bool xfer = false;
       for (size_t col = 0; col < L::battle_award_columns; ++col) {
           auto &pend = mem<int32_t>(p.battle_awards_pending + off + col * 4),
                &val = mem<int32_t>(p.battle_awards_values + off + col * 4);
           const auto cnt = int32_t(std::min(uint32_t(std::max(pend, 0)), steps));
           val += cnt, pend -= cnt, xfer |= cnt != 0;
       } jmp(c, xfer ? p.battle_awards_sound : p.battle_awards_next));
   H(p.battle_exit_step, auto& val = mem(P().battle_exit_age); const auto bef = val;
     c.rax = step_down(res_clocks, val, frame.active, mem(P().battle_outer_state));
     c.cmp32((frame.active ? bef > 30 && val <= 30 : val == 30) ? 30 : 31, 30));
   B(p.result_events, result_event); B(p.result_periods, result_period); B(p.result_countdowns, result_countdown);
   B(p.result_countups, result_countup); B(p.battle_events, battle_event); B(p.battle_numbers, battle_numbers);
   B(p.battle_number_cues, battle_number_cue); B(p.battle_countdowns, battle_countdown_step);
   B(p.battle_countdown_cues, battle_countdown_cue); return h)
FN(std::vector<InlineHook> effect_inline_hooks(), using namespace effect_ns; const auto& p = P();
   std::vector<InlineHook> h;
   H(p.gf_effect_step, auto& age = mem<int32_t>(P().gf_effect_age); const auto bef = age;
     const auto amt = frame.active ? gf_effect_clock.advance(frame.serial, frame.elapsed, age != gf_effect_expected)
                                   : 1U;
     gf_effect_expected = age = effect_counter(age, amt); c.rax = uint32_t(!frame.active && bef >= 8 ? bef : age);
     jmp(c, P().gf_effect_next));
   H(p.combo_effect_step, c.rax = step_down(eff_clocks, mem(P().combo_effect_age)));
   H(p.end_event, auto& age = mem(P().end_age); const auto pt = uint32_t(c.rcx);
     const bool due = frame.active ? (age = tl_begin(ending, age, pt), ending.event(ending_cue, pt)) : age == pt;
     c.cmp32(due ? pt : pt + 1, pt));
   H(p.end_step, WHEN(!frame.active, ++mem(P().end_age)));
   H(p.hud_phase_step, auto& age = mem(P().hud_age);
     age = (age + (frame.active ? eff_clocks[&age].advance(age, 0, frame.serial, frame.elapsed) : 1U)) & 4095;
     WHEN(frame.active, eff_clocks[&age].finish(age)); c.rax = age);
   H(p.hud_countdown_step, step_down(eff_clocks, mem(P().hud_countdowns + c.r10)));
   H(p.spinner_step, c.step32(step_up(eff_clocks, mem(P().spinner_age))));
   H(p.gf_overlay_hit, auto& val = mem<int32_t>(P().gf_overlay_hit_value + c.r10); auto& s = short_effects[&val];
     const auto amt = frame.active ? s.clock.advance(frame.serial, frame.elapsed, val != s.expected) : 1U;
     c.rax = uint32_t(s.expected = val = effect_counter(val, amt)); jmp(c, P().gf_overlay_hit_next));
   H(
       p.gf_number_step, auto& val = fld(c.rbx), &age = fld(c.rbx, L::gf_number_age);
       auto& stp = fld<int32_t>(c.rbx, L::gf_number_step); c.rdx = age; c.r14 = val; if (!frame.active) return;
       const auto goal = uint32_t(c.rdi); auto& clk = eff_clocks[&age];
       const auto amt = std::max(clk.advance(age, goal, frame.serial, frame.elapsed),
                                 clk.restarted(age, goal, frame.serial) ? 1U : 0U);
       int32_t disp = 0; for (uint32_t t = 0; t < std::min(amt, 8U); ++t) {
           c.r14 = val, c.rdx = age;
           if (int32_t(age) >= 7) {
               val = goal, stp = disp = 0;
               break;
           }
           disp = stp, val = stp < 0 && int64_t(int32_t(val)) < -int64_t(stp) ? 0 : val + uint32_t(stp), ++age;
       } clk.finish(age);
       c.rdi = val; fld<int32_t>(c.native_rsp(), L::gf_number_stack_step) = disp; jmp(c, P().gf_number_next));
   H(p.shutter_fade, auto& st = fld<int32_t>(c.rsi); auto& uage = fld(c.rsi, L::shutter_fade_age);
     float smp = float(uage);
     WHEN(frame.active,
          (step_up(eff_clocks, uage, uint32_t(st) ^ (uint32_t(c.r8) << 16), 10),
           smp = config.animation_timing == 2 ? std::min(10.f, float(uage) + float(eff_clocks[&uage].clock.phase))
                                              : float(uage)));
     const float alpha = st > 0 ? 1 - smp / 10.f : smp / 10.f; fld<float>(c.rcx, L::shutter_alpha) = alpha;
     c.rdx = uage; c.rax = frame.active ? uage : ++uage; set_ymm(c, 0, smp, true); set_ymm(c, 1, alpha, true);
     c.cmp32(uage, 10));
   H(
       p.spinner_fade, auto& alpha = mem<int32_t>(P().spinner_alpha);
       const bool vis = mem<uint8_t>(P().spinner_visible) != 0; if (frame.active) {
           auto& s = spinner_alpha;
           const bool fresh = !s.initialized || s.expected != alpha || s.serial + 1 < frame.serial;
           WHEN(fresh, s.value = alpha);
           const double amt = fresh ? 8 : (s.serial != frame.serial ? valid_elapsed(frame.elapsed) * 480 : 0);
           s.value = std::clamp(s.value + (vis ? amt : -amt), 0., 255.);
           s.expected = alpha = int32_t(s.value + 1e-8), s.serial = frame.serial, s.initialized = true;
       } else alpha = std::clamp(alpha + (vis ? 8 : -8), 0, 255);
       c.rdi = uint32_t(alpha); jmp(c, P().spinner_draw_next));
   H(p.gf_overlay_hold, const auto& p = P(); auto& rem = mem(p.gf_overlay_hold_value + c.r10);
     auto& alpha = mem<float>(p.gf_overlay_hold_alpha + c.r10);
     if (!frame.active) return c.rax = rem, set_ymm(c, 0, alpha, true);
     const auto id = mem(p.gf_overlay_hold_identity + c.r10); auto& clk = eff_clocks[&rem];
     const double dt = (clk.initialized && clk.expected == rem && clk.identity == id &&
                        clk.clock.seen + 1 == frame.serial)
                           ? frame.elapsed
                           : 0;
     const double up = std::min(dt, std::max(0.0, (double(rem) - clk.clock.phase) / 60)),
     rate = 60.0 * mem<float>(p.gf_overlay_step);
     clk.finish(rem -= std::min(rem, clk.advance(rem, id, frame.serial, frame.elapsed)));
     alpha = float(std::clamp(std::min(1.0, double(alpha) + up * rate) - (dt - up) * rate, 0.0, 1.0)); c.rax = rem;
     set_ymm(c, 0, alpha, true); jmp(c, p.gf_overlay_hold_next));
   B(p.overlay_age_steps, overlay_age); B(p.effect_age_steps, effect_age); B(p.gf_overlay_counters, gf_overlay_counter);
   B(p.gf_overlay_fades, gf_overlay_fade); return h)
FN(std::vector<InlineHook> song_inline_hooks(), const auto& p = P(); std::vector<InlineHook> h;
   H(p.song_load_timeout, step_up(song_clocks, fld(c.r8, L::song_load_time)));
   H(p.song_disconnect_age, step_up(song_clocks, fld(c.rax, L::song_disconnect)));
   H(p.song_phase_age, c.rcx = step_up(song_clocks, fld(c.r9, L::song_phase_time)));
   H(p.song_ready_gate, const auto sp = fld<uint8_t>(c.r9, L::song_special);
     if (!frame.active) return c.cmp32(sp, uint8_t(c.rdi));
     const auto v = step_up(song_clocks, fld(c.r9, L::song_local_wait), fld(c.r9, L::song_state), INT32_MAX,
                            sp ? 1.0 : 2.0);
     c.rcx = c.rax = v; jmp(c, v >= (sp ? 71U : 6U) ? P().song_ready_yes : P().song_ready_no));
   H(p.song_post_delay, c.rcx = step_up(song_clocks, mem(P().song_post_age)));
   H(p.song_progress_delay, c.rax = step_up(song_clocks, mem(P().song_progress_age)); c.rdx = (c.rdx & ~255ULL) | 1);
   H(p.song_end_timeout, step_up(song_clocks, fld(c.rbx, L::song_end_time)));
   H(p.song_network_age, c.r9 = step_up(song_clocks, mem(P().song_network_wait)));
   H(p.song_visual_age, step_up(song_clocks, mem(P().song_visual_phase)));
   H(p.song_intro_age, step_up(song_clocks, mem(P().song_intro_wait))); B(p.song_local_waits, song_local_wait);
   B(p.song_hold_steps, song_hold); B(p.song_exit_steps, song_exit_age); return h)
FN(std::vector<InlineHook> service_inline_hooks(bool autoplay), using namespace service_ns; const auto& p = P();
   std::vector<InlineHook> h{{&p.card_error_step, card_err_step<true>}, {&p.card_alternate_step, card_err_step<false>}};
   H(p.judgment_cooldown_step, step_up(svc_clocks, mem(P().judgment_cooldown)));
   H(p.judgment_hold_step, step_up(svc_clocks, mem(P().judgment_hold + c.r15 * 4)));
   H(p.service_light_step, step_up(svc_clocks, mem(P().service_light_age)));
   H(p.qc_schedule, if (!frame.active) return (void)(c.rax = 0x88888889);
     mem(P().qc_age) = tl_begin(qc_clock, mem(P().qc_age)); const auto pulses = qc_clock.periods(0, 60);
     WHEN(pulses, (WHEN(pulses & 1, mem<uint8_t>(P().qc_brightness) = mem<uint8_t>(P().qc_brightness) == 1 ? 127 : 1),
                   mem(P().qc_phase) = (mem(P().qc_phase) + pulses) % 8));
     jmp(c, pulses ? P().qc_due : P().qc_idle));
   H(p.card_error_period, c.cmp32(uint32_t(c.r8), uint32_t(c.rcx));
     jmp(c, (frame.active ? (card_clock.value < 600 && card_clock.periods(180, 180) != 0)
                          : uint32_t(c.r8) == uint32_t(c.rcx))
                ? P().card_error_due
                : P().card_error_idle));
   H(p.card_timeout_step, auto& val = fld(c.rbx, P().card_timeout_offset); auto& clk = svc_deadlines[&val];
     clk.finish(val -= std::min(val, frame.active ? clk.advance(val, 0, frame.serial, frame.elapsed) : 1U));
     c.cmp32(val, uint32_t(c.rbp)));
   H(p.card_release_end, c.cmp32((frame.active && animation_event(mem<void*>(P().card_release_object), int32_t(c.rdi),
                                                                  P().card_release_end.address))
                                     ? 601
                                     : mem(P().card_release_age),
                                 600));
   B(p.service_dialog_steps, dialog); B(p.service_io_steps, io); B(p.service_word_steps, word_countdown);
   B(p.service_poll_steps, poll); B(p.qc_native_steps, qc_native_step); B(p.card_release_steps, card_release);
   if (!autoplay) H(p.judgment_feedback_step, step_up(svc_clocks, fld(c.r14, L::judgment_feedback))); return h)
FN(std::vector<InlineHook> system_inline_hooks(), using namespace system_ns; const auto& p = P();
   std::vector<InlineHook> h;
   H(p.lifecycle_wait_begin, c.rax = mem(P().lifecycle_wait_state); if (!frame.active) return;
     auto& age = mem(P().lifecycle_wait_age); WHEN(age != wait_expected, wait_clock.reset(frame.serial));
     wait_expected = age = uint32_t(
         std::min<uint64_t>(INT32_MAX, uint64_t(age) + wait_clock.advance(frame.serial, frame.elapsed, 120, false))));
   H(p.lifecycle_init_step, auto& age = mem(P().lifecycle_init_age); c.step32(age = tl_begin(init_clock, age)));
   H(p.lifecycle_init_event,
     const bool due = (frame.active && init_clock.initialized)
                          ? (!init_cue.fired || init_cue.epoch != init_clock.epoch) && init_clock.event(init_cue, 4320)
                          : uint32_t(c.rax) == 4320;
     c.cmp32(uint32_t(c.rax), 4320); c.flags = (c.flags & ~64ULL) | (due ? 64 : 0));
   B(p.system_counters, counter); B(p.lifecycle_wait_steps, wait_step); return h)
FN(std::vector<InlineHook> tutorial_inline_hooks(), using namespace tutorial_ns; const auto& p = P();
   std::vector<InlineHook> h;
   H(p.tutorial_begin, const auto& p = P(); const auto st = mem(p.tutorial_state);
     c.rdx = uint64_t(int64_t(int32_t(st))); if (!frame.active) return; double from = 0;
     const double dt = tm.step_rem(mem(p.tutorial_remaining), st, from); auto& pos = mem(p.tutorial_position);
     WHEN(tm.first || pos != tm.position_expected, ++practice_epoch); practice_previous = pos;
     const double run =
         mem<uint8_t>(p.tutorial_pause) ? 0
         : st == p.tutorial_pause_states[0]
             ? std::max(0.0, dt - std::max(0.0, std::min(from, double(p.tutorial_pause_boundaries[0])) -
                                                    std::max(from - dt * 60, double(p.tutorial_pause_boundaries[1]))) /
                                      60)
         : st == p.tutorial_pause_states[1] ? std::clamp((from - p.tutorial_pause_boundaries[1]) / 60, 0.0, dt)
                                            : dt;
     practice_current = tm.step_pos(pos, run));
   H(p.tutorial_end, auto& rem = mem(P().tutorial_remaining);
     !frame.active ? c.step32(uint32_t(c.rax = rem = uint32_t(c.rax) - 1), true)
                   : (tm.remaining_clock.advance(rem, mem(P().tutorial_state), frame.serial, 0),
                      tm.remaining_clock.finish(rem), (void)(c.rax = rem)));
   H(p.tutorial_phase_step, WHEN(!frame.active, mem(P().tutorial_position) += 5)); H(
       p.tutorial_gauge, auto& val = fld<int32_t>(c.r14);
       const auto goal = fld<int32_t>(c.r14, -ptrdiff_t(P().tutorial_gauge_target_distance));
       auto& clk = tut_clocks[&val];
       for (auto amt = frame.active ? clk.advance(uint32_t(val), uint32_t(goal), frame.serial, frame.elapsed) : 1;
            amt--;) {
           const auto nx = val + (goal - val) / 10;
           if (nx == val)
               break;
           val = nx;
       } WHEN(frame.active, clk.finish(uint32_t(val)));
       c.rcx = uint32_t(
           int32_t(val + (frame.active && config.animation_timing == 2 ? ((goal - val) / 10) * clk.clock.phase : 0.0)));
       c.r8 = uint32_t(goal); jmp(c, P().tutorial_gauge_next));
   H(p.tutorial_practice_cue, const auto& p = P(); c.cmp32(uint32_t(c.rdx), uint32_t(c.rax));
     if (!frame.active) return jmp(c, int32_t(c.rdx) > int32_t(c.rax) ? p.tutorial_practice_cue_native
                                                                      : p.tutorial_practice_cue_no);
     auto& gate = practice_cues[c.rdi]; const auto note = uint32_t(c.rcx);
     WHEN(gate.epoch != practice_epoch || gate.note != note, gate = {practice_epoch, note, false});
     const int64_t pt = int64_t(int32_t(note)) - 145;
     const bool due = !gate.fired && int64_t(practice_previous) < pt && int64_t(practice_current) >= pt;
     WHEN(due, (gate.fired = true, c.r13 = fld<uint64_t>(c.native_rsp(), p.tutorial_practice_saved_r13)));
     jmp(c, due ? p.tutorial_practice_cue_yes : p.tutorial_practice_cue_no));
   B(p.tutorial_events, cue); B(p.tutorial_countdowns, countdown); return h)
FN(std::vector<InlineHook> drum_tutorial_inline_hooks(), using namespace dm_tutorial_ns; const auto& p = P();
   std::vector<InlineHook> h;
   H(p.dm_tutorial_begin, const auto& p = P();
     c.rdx = uint64_t(int64_t(int32_t(entry_state = mem(p.dm_tutorial_state)))); if (!frame.active) return;
     double from = 0; const double dt = tm.step_rem(mem(p.dm_tutorial_remaining), entry_state, from);
     const double run = mem<uint8_t>(p.dm_tutorial_pause) ? 0
                        : entry_state == 46
                            ? std::max(0.0,
                                       dt - std::max(0.0, std::min(from, 480.0) - std::max(from - dt * 60, 240.0)) / 60)
                            : dt;
     tm.step_pos(mem(p.dm_tutorial_position), run));
   H(p.dm_tutorial_end, const auto& p = P(); auto& ph = mem(p.dm_tutorial_phase);
     if (!frame.active) return (void)(c.rax = ph); const auto left = mem(p.dm_tutorial_remaining);
     tm.remaining_clock.advance(left, mem(p.dm_tutorial_state), frame.serial, 0); tm.remaining_clock.finish(left);
     WHEN(entry_state == 46, mem<uint8_t>(p.dm_tutorial_pause) = tm.current <= 480 && tm.current > 240);
     phase_clock.finish(ph = (ph + phase_clock.advance(ph, 0, frame.serial, frame.elapsed)) % 32); c.rax = ph;
     jmp(c, p.dm_tutorial_end_next));
   H(p.dm_tutorial_step,
     WHEN(!frame.active, c.step32(mem(P().dm_tutorial_remaining) = uint32_t(c.rax = uint32_t(c.rax) - 1), true)));
   H(p.dm_tutorial_position_step, WHEN(!frame.active, mem(P().dm_tutorial_position) += 5)); H(
       p.dm_tutorial_gauge, const auto& p = P(); auto& val = mem<int32_t>(p.dm_tutorial_gauge_value);
       c.rcx = uint32_t(val); if (!frame.active) return; auto& goal = mem<int32_t>(p.dm_tutorial_gauge_target);
       auto stp =
           [&](int& g, int v) {
               g = (entry_state == 52 && g < 3000)   ? std::min(3000, g + 16)
                   : (entry_state == 54 && g > 0)    ? std::max(0, g - 32)
                   : (entry_state == 56 && g < 2200) ? g + 32
                                                     : g;
               return v + (g - v) / 10;
           };
       for (auto amt = gauge_clock.advance(uint32_t(val), 0, frame.serial, frame.elapsed); amt--;) {
           const auto og = goal, nx = stp(goal, val);
           if (nx == val && goal == og)
               break;
           val = nx;
       } gauge_clock.finish(uint32_t(val));
       int g = goal;
       c.rcx = uint32_t(int32_t(val +
                                (config.animation_timing == 2 ? (stp(g, val) - val) * gauge_clock.clock.phase : 0.0)));
       c.r8 = uint32_t(goal); jmp(c, p.dm_tutorial_gauge_next));
   H(p.dm_tutorial_effect, const auto& p = P(); auto& left = fld(c.rsi);
     if (!frame.active) return (void)(c.rax = left, c.rcx = fld<uintptr_t>(c.rdi, p.dm_tutorial_effect_object_offset));
     countdown(left, left); const uint32_t smp = left ? 8 - left : 0;
     const auto set = reinterpret_cast<uint64_t(__fastcall*)(uintptr_t, uint32_t)>(at(p.dm_tutorial_clip_frame));
     set(fld<uintptr_t>(c.rdi, p.dm_tutorial_effect_object_offset), smp); c.rax = set(fld<uintptr_t>(c.rdi), smp);
     WHEN(left, c.rbx = smp); jmp(c, p.dm_tutorial_effect_next));
   B(p.dm_tutorial_events, event); B(p.dm_tutorial_periods, period); B(p.dm_tutorial_delays, delay);
   B(p.dm_tutorial_demo, demo); return h)
FN(std::vector<InlineHook> summary_inline_hooks(), const auto& p = P(); std::vector<InlineHook> h;
   H(p.summary_step, step_up(sum_clocks, mem(P().summary_overall));
     c.step32(uint32_t(c.r9 = tl_begin(sum_timeline, uint32_t(c.r9), mem(P().summary_state)))));
   H(p.summary_event, c.cmp32(uint32_t(c.rcx), 60);
     jmp(c, (frame.active ? sum_timeline.event(sum_reveal, 60) : uint32_t(c.rcx) == 60) ? P().summary_event_yes
                                                                                        : P().summary_event_no));
   B(p.summary_periods, sum_period); return h)
FN(std::vector<InlineHook> minigame_inline_hooks(), using namespace mini_ns; const auto& p = P();
   std::vector<InlineHook> h{{&p.mini_particle0, particle_lin<3>},
                             {&p.mini_particle1, particle_lin<5>},
                             {&p.mini_particle2, particle_turn<false>},
                             {&p.mini_particle3, particle_turn<true>}};
   H(p.mini_age, c.step32(clocks[c.rcx + M::age].expected = fld(c.rcx, M::age) =
                              clocks[c.rcx + M::age].begin(fld(c.rcx, M::age))));
   H(p.mini_player_atlas, atlas(c.rcx, M::player_tile, M::player_step, 3, 15); c.rsi = 0; c.rdi = c.r8;
     c.r12 = int64_t(int32_t(c.rdx)); c.rbx = c.rcx; jmp(c, P().mini_player_atlas_next));
   H(p.mini_enemy_atlas, atlas(c.rcx, M::enemy_tile, M::enemy_step, 15, 2); c.rsi = 0; c.rdi = c.rdx; c.rbx = c.rcx;
     jmp(c, P().mini_enemy_atlas_next));
   H(p.mini_debris_atlas, atlas(c.r10, 0, M::debris_step, 5, 2); jmp(c, P().mini_debris_atlas_next));
   H(p.mini_debris_motion,
     copy_sc(c, 1, 6, float(fld<float>(c.r10, M::debris_position) + get_ymm(c, 6) * clocks[c.r10].dt)));
   H(p.mini_fall, gravity(c.rbx, clocks[c.rbx + M::player_tile].dt, cst(P().mini_gravity), cst(P().mini_exit_floor));
     jmp(c, P().mini_fall_next));
   H(p.mini_player_velocity, const double dt = clocks[c.rbx + M::player_tile].dt, a = get_ymm(c, 0),
     v = fld<float>(c.rbx, M::player_vx);
     player_positions[c.rbx] = float(fld<float>(c.rbx, M::player_x) + v * dt + a * dt * (dt + 1) * .5);
     copy_sc(c, 0, 0, float(v + a * dt)));
   H(p.mini_player_motion, copy_sc(c, 5, 9, player_positions[c.rbx]); fld<float>(c.rbx, M::player_vx) = get_ymm(c, 0));
   H(p.mini_bursts, for (size_t i = 0; i < M::burst_count; ++i) {
         const auto b = c.rbx + M::burst_begin + i * M::burst_stride;
         fld<uint8_t>(b, M::burst_active) ? atlas(b, 0, M::burst_step, 1, 12, true, M::burst_active)
                                          : (void)clocks.erase(b);
     } jmp(c, P().mini_bursts_next));
   H(p.mini_banner, const auto& p = P(); const auto b = c.rbx; auto& nat = fld(b, M::banner_age); double cur, prev;
     {
         auto& clk = clocks[b + M::banner_age];
         clk.expected = nat = clk.begin(nat, fld(b, M::banner_kind)), cur = clk.time, prev = clk.previous;
     } const auto bef = std::max(0., std::min(cur, 120.) - std::min(prev, 120.)),
     aft = std::max(0., cur - std::max(prev, 120.));
     auto& a = clocks[b + M::banner_alpha]; auto& alpha = fld<uint8_t>(b, M::banner_alpha);
     WHEN(!a.initialized || a.expected != alpha || prev == 0, (a.time = alpha, a.initialized = true));
     if (fld(b, M::banner_kind) < 3) a.time = std::min(255., a.time + 10 * bef); else {
         const float lim =
             cst(p.mini_banner_scale) / fld<float>(fld<uintptr_t>(b, M::banner_resource), M::resource_height);
         auto &sc = fld<float>(b, M::banner_scale), &ang = fld<float>(b, M::banner_rotation);
         sc = float(std::min(double(lim), sc + fld<float>(b, M::banner_vscale) * bef));
         ang = float(std::min(double(cst(p.mini_banner_rotation)), ang + fld<float>(b, M::banner_vrotation) * bef));
     } a.expected = alpha = uint8_t(a.time = std::max(0., a.time - 10 * aft));
     WHEN(aft > 0 && !alpha, fld<uint8_t>(b, M::enabled) = 0); jmp(c, p.mini_banner_next));
   H(p.mini_hurt, const auto& p = P(); const auto b = c.rbx; auto& nat = fld(b, M::hurt_age);
     auto& clk = clocks[b + M::hurt_age]; clk.expected = nat = clk.begin(nat); WHEN(
         clk.previous < 60 && clk.time >= 60,
         reinterpret_cast<uint64_t(__fastcall*)(unsigned, unsigned, unsigned, unsigned, unsigned, unsigned, unsigned)>(
             at(p.keysound))(3, 127, 0, 127, 64, 0, 1));
     auto& st = fld(b, M::player_state) = 2; if (clk.time <= 60) return jmp(c, p.mini_hurt_wait);
     gravity(b, std::max(0., std::min(clk.time, 180.) - std::max(clk.previous, 60.)), cst(p.mini_gravity),
             cst(p.mini_floor));
     fld<uint8_t>(b, M::player_alpha) = nat % 3 == 0 ? 26 : 255; c.rax = 2;
     WHEN(clk.time >= 180, (nat = 0, clk.initialized = false, fld<uint8_t>(b, M::player_alpha) = 255,
                            fld<uint8_t>(b, M::hurt_flag) = 0, c.rax = st = 3));
     jmp(c, p.mini_hurt_next));
   H(p.mini_enemy_intro, const auto& p = P(); const auto b = c.rcx;
     const double dt = clocks[b + M::enemy_tile].dt, bnd = cst(p.mini_enemy_bound);
     auto &x = fld<float>(b, M::enemy_x), &y = fld<float>(b, M::enemy_y);
     x += float(oscillator(fld<float>(b, M::enemy_vx), fld<float>(b, M::enemy_ax), dt, bnd));
     y +=
     float(oscillator(fld<float>(b, M::enemy_vy), fld<float>(b, M::enemy_ay), dt, bnd) - cst(p.mini_enemy_drift) * dt);
     WHEN(y <= cst(p.mini_enemy_target),
          (x = cst(p.mini_enemy_reset_x), y = cst(p.mini_enemy_target), fld(b, M::enemy_state) = 2));
     jmp(c, p.mini_enemy_next));
   H(p.mini_enemy_spawn, auto& av = fld(c.rcx, M::enemy_spawn_age); auto& clk = clocks[c.rcx + M::enemy_spawn_age];
     const auto per = std::max(1U, fld(c.rcx, M::enemy_interval)); c.step32(uint32_t(c.rax = av = clk.begin(av)));
     av >= per ? (void)(clk.time = std::fmod(clk.time, double(per)), clk.expected = 0) : (void)(clk.expected = av));
   H(p.mini_enemy_death, auto& clk = clocks[c.rcx + M::enemy_death_age];
     clk.expected = uint32_t(c.r8 = fld(c.rcx, M::enemy_death_age) = clk.begin(fld(c.rcx, M::enemy_death_age)));
     jmp(c, std::floor(clk.previous / 10) != std::floor(clk.time / 10) ? P().mini_enemy_death_due
                                                                       : P().mini_enemy_death_next));
   H(p.mini_spin, const double dt = motions[c.rbx].dt, low = cst(P().mini_spin_low), w = cst(P().mini_spin_high) - low;
     auto &ang = fld<float>(c.rbx, M::particle_angle), &vel = fld<float>(c.rbx, M::particle_spin);
     if (w > 0 && vel != 0 && dt > 0) {
         const double pos = std::clamp(double(ang) - low, 0., w),
                      end = std::fmod((vel >= 0 ? pos : 2 * w - pos) + std::abs(vel) * dt, 2 * w);
         ang = float(low + (end < w ? end : 2 * w - end)), vel = std::copysign(vel, end < w ? 1.f : -1.f);
     } jmp(c, P().mini_spin_next));
   return h)
FN(std::vector<InlineHook> arena_inline_hooks(), const auto& p = P(); std::vector<InlineHook> h;
   H(p.arena_event, c.cmp32(uint32_t(c.rax), 300);
     c.flags = (c.flags & ~64ULL) |
               ((frame.active ? arena_timeline.event(arena_reveal, 300) : uint32_t(c.rax) == 300) ? 64 : 0));
   H(p.arena_gesture0, c.cmp32(arena_cd(mem(P().arena_gesture_age0), true) + 1, 1));
   H(p.arena_gesture1, c.rcx = arena_cd(mem(P().arena_gesture_age1), true);
     mem(P().arena_gesture_count0) = uint32_t(c.rax));
   H(p.arena_voice_delay, c.cmp32(uint32_t(c.rax = arena_cd(fld(c.rsi), false)) + 1, 1)); B(p.arena_steps, arena_step);
   B(p.frame_events, frame_event); return h)
FN(std::vector<InlineHook> options_inline_hooks(), return {{&P().selection_frame_cue, selection_cue},
                                                           {&P().selection_ready, selection_ready},
                                                           {&P().category_ready, selection_ready}})
FN(std::vector<InlineHook> scene_inline_hooks(bool autoplay), const auto& p = P();
   std::vector<InlineHook> h{{&p.hit_effect_short, hit_effect<false>},
                             {&p.hit_effect_long, hit_effect<true>},
                             {&p.secondary_countdown0, secondary_countdown},
                             {&p.secondary_countdown1, secondary_countdown}};
   H(p.secondary_at20, auto* sc = frame.active ? secondary_clocks.find_ptr(reinterpret_cast<void*>(c.rbx)) : nullptr;
     const bool cr = frame.active ? (sc && sc->cross20 && uint32_t(c.rax) == sc->displayed_age) : uint32_t(c.rax) == 20;
     WHEN(sc, sc->cross20 = false); jmp(c, cr ? P().secondary_at20_yes : P().secondary_at20_no));
   H(p.secondary_age_step, c.rax = frame.active ? fld(c.rbx, L::secondary_age) : ++fld(c.rbx, L::secondary_age));
   H(p.tally_step, WHEN(!frame.active, c.rax = uint32_t(c.rax) + 1); c.cmp32(uint32_t(c.r13), mem(P().tally_state))); H(
       p.preview_countdown, auto& val = fld<int32_t>(c.r8 + c.r9); bool due = false;
       if (!frame.active) WHEN((due = --val <= 0), val = L::preview_event_period); else {
           auto& clk = preview_clocks[&val];
           const auto rem = int64_t(val) - clk.step(uint32_t(val));
           clk.set(uint32_t(val = (due = rem <= 0) ? L::preview_event_period - int32_t((-rem) % L::preview_event_period)
                                                   : int32_t(rem)));
       } jmp(c, due ? P().preview_event : P().preview_next));
   H(p.tally_numbers, if (!frame.active) return c.cmp32(mem(P().tally_age), uint32_t(c.r9));
     tally_clock.synchronize(mem(P().tally_age), mem(P().tally_state), frame.serial);
     const auto steps = tally_clock.steps_from(uint32_t(c.r9));
     auto* vals = &fld<int32_t>(c.rcx, L::tally_value_offset);
     const auto* goals = &fld<const int32_t>(c.rcx, L::tally_target_offset);
     for (size_t k = 0; tally_clock.value >= uint32_t(c.r9) && k < L::tally_columns; ++k)
         vals[k] = int32_t(std::min(int64_t(goals[k]), int64_t(vals[k]) + std::max(goals[k] / 60, 1) * int64_t(steps)));
     jmp(c, P().tally_number_next));
   H(p.speed_sample, auto* ptr = &fld<uint8_t>(c.rdx + c.r8, L::option_speed_age);
     const auto* sc = (frame.active && config.animation_timing == 2) ? speed_clocks.find_ptr(ptr) : nullptr;
     const float age = float(uint32_t(c.rax)) +
                       ((sc && sc->clock.seen == frame.serial && sc->expected == *ptr) ? float(sc->clock.phase) : 0.f);
     set_ymm(c, 0, age); set_ymm(c, 1, get_ymm(c, 1) * age));
   B(p.preview_steps, preview_position); B(p.preview_samples, preview_sample); B(p.tally_events, tally_event);
   B(p.speed_steps, speed_step); B(p.controller_time_reads, controller_sample);
   for (auto grp : {result_inline_hooks(), effect_inline_hooks(), song_inline_hooks(), service_inline_hooks(autoplay),
                    system_inline_hooks(), timer_inline_hooks(), tutorial_inline_hooks(), drum_tutorial_inline_hooks(),
                    summary_inline_hooks(), minigame_inline_hooks(), arena_inline_hooks(), options_inline_hooks()})
       h.insert(h.end(), grp.begin(), grp.end());
   return h)
} // namespace gd
#undef B
#undef H
#undef IH
#undef HK
#undef FN
#undef WHEN
