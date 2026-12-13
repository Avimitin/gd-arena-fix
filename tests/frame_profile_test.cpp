#include "../src/frame_profile.h"
#include "../src/scene_timing.h"
#include <filesystem>
#include <fstream>
#include <thread>

static bool forwarded = true;
static int64_t __fastcall native_draw(int player, float x, float y, float tail, int lane, unsigned char alpha, int hit,
                                      unsigned mode, unsigned char skin) {
    forwarded &= x == 90 && tail == 20 && lane == 4 && (hit == 0 || hit == 1) && mode == 1 && skin <= 2;
    forwarded &= alpha == (hit ? 50 : player && y == 500 ? 96 : 255);
    return 77;
}
static decltype(&native_draw) draw;
static int64_t __fastcall native_position(int player, int lane, float until, float tail, float speed, int hit,
                                          unsigned mode, unsigned char skin) {
    forwarded &= speed == float(player + 1);
    const auto y = until == 40 ? 900.f : 500.f;
    return draw(player, 90, y, tail, lane, hit ? 50 : player && y == 500 ? 96 : 255, hit, mode, skin);
}
static decltype(&native_position) position;
static int64_t __fastcall native_batch(int player, float, unsigned, int64_t, unsigned char) {
    for (float until : {10.f, -5.f, 40.f}) // upcoming, past, off screen
        forwarded &= position(player, 4, until, 20, float(player + 1), 0, 1, 2) == 77;
    for (unsigned char family : std::array<unsigned char, 3>{0, 1, 2})
        forwarded &= position(player, 4, 10, 20, float(player + 1), 1, 1, family) == 77;
    return 1;
}

int wmain(int argc, wchar_t** argv) {
    if (argc != 2)
        return 1;
    namespace fs = std::filesystem;
    using namespace gd;
    const auto ini = fs::path(argv[1]) / L"gd-arena-fix.ini";
    auto marker = ini;
    marker.replace_extension(L".profile-once");
    profile::arm(ini.c_str());
    if (profile::mode.load() != profile::Mode::Off)
        return 2;
    std::ofstream(marker) << "not a request";
    profile::arm(ini.c_str());
    if (profile::mode.load() != profile::Mode::Off)
        return 3;
    std::ofstream(marker, std::ios::trunc).close();
    config.refresh = 144;
    config.note_smoothing = true;
    config.diagnostics = false;
    target::select(target::supported[0]->sha256);
    auto fixture = target::get();
    uint8_t options[target::layout::note_artwork + 13]{};
    options[target::layout::note_fade2 + 1] = 1;
    options[target::layout::note_artwork + target::layout::note_artwork_stride] = 5;
    const uint8_t* ptr = options;
    uint32_t machine = 3;
    fixture.preferred_base = 0;
    game = nullptr;
    fixture.note_options = reinterpret_cast<uintptr_t>(&ptr);
    fixture.machine_class = reinterpret_cast<uintptr_t>(&machine);
    target::selected = &fixture;
    config.profile_notes = profile::requested(ini.c_str());
    config.refresh = 60;
    config.note_smoothing = false;
    if (note_diagnostic_hooks().size() != 3)
        return 7;
    config.refresh = 144;
    config.note_smoothing = true;
    const auto hooks = note_diagnostic_hooks();
    if (hooks.size() != 3 || hooks.front().address != target::get().note_batch.address)
        return 6;
    *hooks.front().original = reinterpret_cast<void*>(native_batch);
    *hooks[1].original = reinterpret_cast<void*>(native_position);
    *hooks[2].original = reinterpret_cast<void*>(native_draw);
    position = reinterpret_cast<decltype(position)>(hooks[1].replacement);
    draw = reinterpret_cast<decltype(draw)>(hooks[2].replacement);
    const auto batch = reinterpret_cast<decltype(&native_batch)>(hooks.front().replacement);
    profile::arm(ini.c_str(), 800);
    if (profile::mode.load() != profile::Mode::Armed)
        return 4;
    profile::gameplay();
    const auto start = seconds();
    std::thread worker([] {
        while (profile::recording()) {
            profile::Scope span{"Video read"};
            Sleep(8);
        }
    });
    unsigned frame = 0;
    while (profile::recording() && seconds() - start < 5) {
        profile::Scope span{"Game frame"};
        begin_scene_frame(frame + 1, .007);
        if (frame)
            note_present_interval(.007);
        for (int player : {0, 1}) {
            const float time = 300.f * (player + 1) + frame * 2.1f;
            batch(player, time, 0, 0, 0);
            batch(player, time, 0, 0, 0);
        }
        end_scene_frame();
        const auto now = seconds();
        profile::record("Drum clock", now, now, frame * 7000, frame * 7000);
        Sleep(frame++ % 5 == 0 ? 18 : 5);
        profile::presented(seconds());
    }
    worker.join();
    while (fs::exists(marker) && seconds() - start < 8)
        Sleep(20);
    if (!forwarded)
        return 8;
    return fs::exists(marker) ? 5 : 0;
}
