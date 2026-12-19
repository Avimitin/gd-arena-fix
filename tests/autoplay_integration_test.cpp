#include "../src/autoplay.h"
#include "../src/mod.h"
#include "../src/scene_timing.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <stdexcept>

namespace {
using gd::AutoplayMode;

void check(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}
void write(void* destination, const void* bytes, size_t size) {
    check(gd::write_memory(destination, bytes, size), "could not write synthetic image");
}
void seed_patches(bool enabled) {
    for (const auto& patch : gd::target::get().autoplay_patches) {
        const auto& bytes = enabled ? patch.after : patch.before;
        write(gd::at(patch.address), bytes.storage.data(), bytes.length);
    }
}
void expect_rejected(bool requested) {
    try {
        gd::detect_autoplay(requested);
    } catch (const std::runtime_error&) {
        return;
    }
    throw std::runtime_error("accepted partial or unknown AUTOPLAY bytes");
}
void selection_test() {
    const auto& patches = gd::target::get().autoplay_patches;
    seed_patches(false);
    check(gd::detect_autoplay(false) == AutoplayMode::Off, "stock image defaults to manual play");
    check(gd::detect_autoplay(true) == AutoplayMode::BuiltIn, "stock image supports built-in AUTOPLAY");
    const uint8_t unknown = 0xcc;
    write(gd::at(patches.back().address), &unknown, 1);
    expect_rejected(true);

    seed_patches(true);
    check(gd::detect_autoplay(false) == AutoplayMode::External, "automatically recognizes external AUTOPLAY");
    check(gd::detect_autoplay(true) == AutoplayMode::External, "explicit selection recognizes external AUTOPLAY");
    const auto& first = patches.front();
    write(gd::at(first.address), first.before.storage.data(), first.before.length);
    expect_rejected(false);
    expect_rejected(true);
    write(gd::at(first.address), &unknown, 1);
    expect_rejected(false);
}

// A stand-in for the game's Wailing function, entered with the native ECX player index.
unsigned callbacks = 0;
uint32_t last_player = UINT32_MAX;
void wail(uint32_t player) {
    ++callbacks;
    last_player = player;
}
int32_t displacement(const uint8_t* operand) {
    int32_t value;
    std::memcpy(&value, operand, sizeof(value));
    return value;
}
struct Player {
    uint8_t padding[gd::target::layout::judgment_feedback - 1]{};
    uint8_t active = 0;
    uint32_t queue = 0;
};
static_assert(offsetof(Player, queue) == gd::target::layout::judgment_feedback);

void feedback_test(AutoplayMode mode, uint64_t serial, uint8_t& preview_silent, uint8_t& preview_check) {
    const auto& patch = gd::target::get().autoplay_patches[gd::target::autoplay_feedback_index];
    const bool external = mode == AutoplayMode::External;
    seed_patches(external);
    auto* site = static_cast<uint8_t*>(gd::at(patch.address));
    const auto& source = external ? patch.after : patch.before;
    auto bridge = gd::prepare_autoplay_feedback(mode);
    check(!std::memcmp(site, source.storage.data(), source.length), "preparing a bridge changed the game image");
    check(bridge.replacement.size() == 55 && bridge.replacement.size() == patch.after.length,
          "replacement must cover the complete feedback block");
    const auto jump_target = reinterpret_cast<intptr_t>(site) + 5 + displacement(bridge.replacement.data() + 1);
    check(bridge.replacement[0] == 0xe9 && jump_target == reinterpret_cast<intptr_t>(bridge.memory.get()),
          "feedback entry must jump to the live bridge");
    check(std::equal(bridge.replacement.begin() + 7, bridge.replacement.end(), patch.after.storage.begin() + 7),
          "the native AUTOPLAY consumer and callback must retain their original relative addresses");
    constexpr ptrdiff_t stock_call = 18, autoplay_call = 43;
    check(patch.before.storage[stock_call] == 0xe8 && patch.after.storage[autoplay_call] == 0xe8,
          "feedback call opcodes");
    const auto stock_target = stock_call + 5 + displacement(patch.before.storage.data() + stock_call + 1);
    const auto autoplay_target = autoplay_call + 5 + displacement(patch.after.storage.data() + autoplay_call + 1);
    check(stock_target == autoplay_target, "manual and AUTOPLAY feedback must call the same game function");
    check(site + stock_target == gd::at(gd::target::get().autoplay_wail),
          "elapsed-time catch-up must use the native feedback callback");

    // Windows x64 caller: save RBX/R14, reserve shadow space, set R14=player and EBX=index.
    const uint8_t prologue[]{0x53, 0x41, 0x56, 0x48, 0x83, 0xec, 0x28, 0x49, 0x89, 0xce, 0x89, 0xd3};
    const uint8_t epilogue[]{0x48, 0x83, 0xc4, 0x28, 0x41, 0x5e, 0x5b, 0xc3};
    uint8_t callback[]{0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xe0}; // mov rax, wail; jmp rax
    const auto observer = reinterpret_cast<uintptr_t>(&wail);
    std::memcpy(callback + 2, &observer, sizeof(observer));
    write(site + stock_target, callback, sizeof(callback));
    write(site - sizeof(prologue), prologue, sizeof(prologue));
    write(site + bridge.replacement.size(), epilogue, sizeof(epilogue));
    write(site, bridge.replacement.data(), bridge.replacement.size());
    const auto step = reinterpret_cast<void (*)(Player*, unsigned)>(site - sizeof(prologue));

    Player player{};
    callbacks = 0;
    last_player = UINT32_MAX;
    player.queue = 1;
    auto frame = [&](double seconds) {
        gd::begin_scene_frame(serial++, seconds);
        step(&player, 1);
        gd::end_scene_frame();
    };
    constexpr double dt = 1.0 / 120;
    frame(dt);
    for (unsigned i = 1; i < 30; ++i)
        frame(dt);
    check(callbacks == 0 && player.active, "a 120 Hz render cadence fired Wailing before 250 ms");
    frame(dt);
    check(callbacks == 1 && last_player == 1 && !player.active && !player.queue,
          "the due hit must call native Wailing once for the right player and drain the queue");

    player.queue |= 1;
    frame(dt);
    player.queue |= 1;
    frame(dt);
    frame(0.25);
    check(callbacks == 3 && last_player == 1 && !player.queue,
          "two hits maturing across a long frame must both reach native Wailing");
    frame(dt);
    check(callbacks == 3, "an empty queue repeated a Wailing callback");

    preview_silent = 1;
    preview_check = 0;
    player.active = 1;
    player.queue = 1;
    frame(0.25);
    check(callbacks == 3 && !player.active && !player.queue,
          "silent Settings preview clears feedback queue without invoking Wailing");

    preview_check = 1;
    player.queue = 1;
    frame(dt);
    frame(0.25);
    check(callbacks == 4 && !player.queue, "Settings Check Mode keeps feedback active");
    preview_silent = 0;
    preview_check = 0;
}
} // namespace

int main() {
    try {
        auto fixture = gd::target::delta;
        gd::target::selected = &fixture;
        const auto& profile = gd::target::get();
        const auto& text = profile.build.sections.front();
        const size_t image_size = size_t(text.rva) + text.virtual_size;
        std::unique_ptr<void, gd::FreeBridge> image(
            VirtualAlloc(nullptr, image_size, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READ));
        check(image != nullptr, "allocate synthetic game text");
        gd::game = static_cast<HMODULE>(image.get());
        uint8_t preview_silent = 0, preview_check = 0;
        fixture.options_preview_silent = fixture.preferred_base + (reinterpret_cast<uintptr_t>(&preview_silent) -
                                                                   reinterpret_cast<uintptr_t>(image.get()));
        fixture.options_preview_check = fixture.preferred_base + (reinterpret_cast<uintptr_t>(&preview_check) -
                                                                  reinterpret_cast<uintptr_t>(image.get()));
        for (const auto& patch : profile.autoplay_patches) {
            const auto rva = patch.address - profile.preferred_base;
            check(rva >= text.rva && rva < image_size && patch.before.length == patch.after.length &&
                      patch.before.length <= image_size - rva,
                  "AUTOPLAY site must fit in the game text section");
        }
        selection_test();
        feedback_test(AutoplayMode::BuiltIn, 1, preview_silent, preview_check);
        feedback_test(AutoplayMode::External, 1000, preview_silent, preview_check);
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
