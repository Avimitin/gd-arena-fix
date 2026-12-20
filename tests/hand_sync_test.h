#pragma once
#include "../src/config.h"
#include "../src/hand_sync.h"

static void hand_sync_test() {
    using namespace gd::hand_sync;
    static_assert(ticks(0) == 0 && ticks(1) == 0 && ticks(2) == 1 && ticks(45) == 14 && ticks(100) == 30);
    static std::vector<Pick> calls;
    native_judge = [](unsigned p, uint8_t* state, void* score, int held, uint8_t* n0, uint8_t* n1, uint8_t* n2, int d0,
                      int d1, int d2, uint8_t sound, uint8_t mode, uint8_t any) -> int64_t {
        calls.push_back({p, state, score, held, {n0, n1, n2}, {d0, d1, d2}, sound, mode, any});
        return 42;
    };
    wchar_t dir[MAX_PATH]{}, path[MAX_PATH]{};
    for (auto* name : {L"GDMOD_HandSync", L"GDMOD_HandSyncMs", L"GDMOD_HandSyncReplacedPickCountsAsMiss",
                       L"GDMOD_HandSyncJudgeAtPick"})
        SetEnvironmentVariableW(name, nullptr);
    check(GetTempPathW(MAX_PATH, dir) && GetTempFileNameW(dir, L"gdh", 0, path), "temporary Hand Sync INI");
    check(!gd::read_config(path).hand_sync_ms, "old INI leaves judgment unchanged");
    WritePrivateProfileStringW(L"display", L"HandSync", L"1", path);
    gd::config = gd::read_config(path);
    check(gd::config.hand_sync_ms == 100 && gd::config.hand_sync_replacement_miss &&
              !gd::config.hand_sync_judge_at_pick,
          "reference defaults when enabled");
    WritePrivateProfileStringW(L"display", L"HandSyncMs", L"101", path);
    check(!gd::read_config(path).hand_sync_ms, "invalid window is inactive");
    WritePrivateProfileStringW(L"display", L"HandSyncMs", L"45", path);
    WritePrivateProfileStringW(L"display", L"HandSyncJudgeAtPick", L"1", path);
    WritePrivateProfileStringW(L"display", L"HandSyncReplacedPickCountsAsMiss", L"0", path);
    const auto custom = gd::read_config(path);
    check(custom.hand_sync_ms == 45 && custom.hand_sync_judge_at_pick && !custom.hand_sync_replacement_miss,
          "custom Hand Sync settings reach the DLL");
    DeleteFileW(path);

    uint8_t state[layout::judgment_player_size]{}, a[64]{}, b[64]{}, c[64]{};
    a[layout::note_frets] = 1;
    b[layout::note_frets] = 2;
    c[layout::note_frets] = 6;
    Pick input{0, state, state, 4, {a, b, c}, {-5, 12, 22}, 1, 1, 0};
    check(input.candidates() == 7, "all three unjudged notes eligible");
    input.frets = 2;
    check(!input.candidates(), "native alternative wins");
    input.frets = 4;
    a[layout::note_frets] = 0;
    check(!input.candidates(), "leading open note is never delayed");
    a[layout::note_frets] = 1;
    input.any_fret = 1;
    check(!input.candidates(), "simplified mode accepts any held fret");
    input.any_fret = 0;
    state[layout::guitar_auto_pick] = 1;
    check(!input.candidates(), "native auto pick bypass");
    state[layout::guitar_auto_pick] = 0;
    input.diff = {-60, 60, 59};
    check(input.candidates() == 4, "strict native timing bounds");
    c[layout::note_status] = 2;
    check(!input.candidates(), "consumed notes are ineligible");
    c[layout::note_status] = 0;
    input.diff = {-5, 12, 22};

    Player p1, p2;
    p1.begin(100, 1);
    p2.begin(100, 2);
    p1.pick(input);
    auto other = input;
    other.player = 1;
    p2.pick(other);
    p1.begin(130, 1);
    p1.finish(6);
    p1.finish(6);
    check(calls.size() == 1 && calls[0].player == 0 && calls[0].notes[0] == c && !calls[0].notes[1] &&
              !calls[0].notes[2] && calls[0].diff[0] == -8 && calls[0].frets == 6 && calls[0].sound && calls[0].mode,
          "inclusive last tick selects one late match at fret time");
    p2.begin(131, 2);
    p2.finish(6);
    check(calls.size() == 2 && calls.back().player == 1 && calls.back().notes == input.notes &&
              calls.back().diff == input.diff && calls.back().frets == 4,
          "P2 expiry replays the original pick");
    p1.pick(input);
    a[layout::note_status] = 1;
    p1.finish(1);
    check(calls.size() == 2, "a newly consumed note cannot resolve");
    p1.pick(input);
    check(calls.size() == 3 && calls.back().frets == 4, "replacement submits the old miss");
    gd::config = custom;
    p1.pick(input);
    p1.begin(140, 1);
    p1.finish(2);
    check(calls.size() == 4 && calls.back().notes[0] == b && calls.back().diff[0] == 12,
          "silent replacement and pick-time grading");
    for (const auto [time, chart] : {std::pair{99, 1}, {265, 1}, {101, 2}}) {
        p1.begin(100, 1);
        p1.pick(input);
        p1.begin(time, chart);
        p1.finish(2);
        check(!p1.eligible && calls.size() == 4, "rewind, stale gap and chart switch drop saved pointers");
    }
    p1.begin(100, 1);
    p1.pick(input);
    input.frets = 2;
    check(p1.pick(input) == 42 && p1.eligible && calls.size() == 5, "valid pick goes straight to native judgment");
    p1.begin(115, 1);
    p1.finish(2);
    check(calls.size() == 6 && calls.back().frets == 4, "45 ms window expires after 14 ticks");
    puts("PASS: Hand Sync eligibility, players, late timing, misses and resets");
}

static void verify_hand_sync_guards() {
    const auto& p = gd::target::get();
    for (auto* site : {&p.guitar_read_frets, &p.guitar_pick_judge, &p.guitar_play_update}) {
        auto& first = gd::memory<uint8_t>(site->address);
        first ^= 1;
        bool rejected = false;
        try {
            gd::install_timing_and_present();
        } catch (const std::runtime_error&) {
            rejected = true;
        }
        first ^= 1;
        check(rejected && gd::memory<uint8_t>(p.present.address) == p.present.signature.storage[0],
              "Hand Sync conflict rejected before installation");
    }
}

static void verify_hand_sync_hooks(bool enabled) {
    using namespace gd::hand_sync;
    const auto& p = gd::target::get();
    for (auto* site : {&p.guitar_pick_judge, &p.guitar_play_update})
        check(enabled ? gd::memory<uint8_t>(site->address) == 0xe9
                      : !memcmp(gd::at(site->address), site->signature.storage.data(), site->signature.length),
              "Hand Sync hook selection");
    if (!enabled)
        return;
    // Simulate the loop's one pick call. Use the actual hooked entry points, fret reader and native judgment
    // trampoline in the mapped image. An inactive score display keeps feedback and sound services out of the test.
    for (auto va : {p.judgment_instrument, p.judgment_charts + layout::guitar_chart_first, p.p1_instrument_input,
                    p.judgment_last_note})
        check(VirtualAlloc(gd::at(va), 8, MEM_COMMIT, PAGE_READWRITE) != nullptr, "commit guitar globals");
    uint8_t options[4608]{};
    auto& opts = gd::memory<void*>(p.judgment_options);
    const auto old_options = std::exchange(opts, options);
    gd::memory<uintptr_t>(p.judgment_charts + layout::guitar_chart_first) = 1;
    static uint8_t state[layout::judgment_player_size]{}, note[64]{};
    note[layout::note_frets] = 3;
    const auto original = native_update;
    native_update = [](unsigned pl, int64_t time, uint8_t, unsigned) -> int64_t {
        if (time == 100)
            reinterpret_cast<Judge>(gd::at(gd::target::get().guitar_pick_judge.address))(
                pl, state, state, 0, note, nullptr, nullptr, 5, 100, 100, 0, 0, 0);
        return 123;
    };
    const auto run = reinterpret_cast<Update>(gd::at(p.guitar_play_update.address));
    gd::memory(p.judgment_instrument) = 0;
    check(run(0, 100, 0, 5) == 123 && !players[0].eligible, "DrumMania never queues a pick");
    gd::memory(p.judgment_instrument) = 1;
    gd::memory(p.p1_instrument_input) = 0;
    check(run(0, 100, 0, 5) == 123 && players[0].eligible && !note[layout::note_status], "native pick deferred");
    gd::memory(p.p1_instrument_input) = 3;
    check(run(0, 105, 0, 5) == 123 && !players[0].eligible && note[layout::note_status] == 2,
          "native fret reader resolves through native judgment");
    native_update = original;
    opts = old_options;
    gd::memory(p.p1_instrument_input) = 0;
    gd::memory(p.judgment_instrument) = 0;
    gd::memory<uintptr_t>(p.judgment_charts + layout::guitar_chart_first) = 0;
    players = {};
    puts("PASS: Hand Sync deferred a pick and Delta marked a hit on the matching fret sample");
}
