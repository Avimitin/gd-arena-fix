#include "mod.h"
#include "autoplay.h"
#include "autoplay_clock.h"
#include "scene_timing.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <unordered_map>

namespace gd {
namespace {
bool matches(uintptr_t address, const auto& bytes) {
    return std::memcmp(at(address), bytes.storage.data(), bytes.length) == 0;
}

// Instruction boundaries in the verified patches.json Wailing block.
// MOV EAX,[R14+feedback] is followed by TEST EAX,EAX. After the native
// shift, MOV EDX,EAX saves the due bit before AND/SETNE/BT and the call.
constexpr size_t test_queue = 7, save_shifted_queue = 13;
void autoplay_feedback(InlineContext& c) {
    const auto& p = target::get();
    const auto block = reinterpret_cast<uintptr_t>(at(p.autoplay_patches[target::autoplay_feedback_index].address));
    auto& mask = *reinterpret_cast<uint32_t*>(c.r14 + target::layout::judgment_feedback);
    const auto& frame = scene_frame();
    static thread_local std::unordered_map<uintptr_t, AutoplayClock> clocks;
    if (!frame.active || !mask) {
        clocks.erase(c.r14);
        c.rax = mask;
        c.ip = block + test_queue;
        return;
    }

    const unsigned due = clocks[c.r14].advance(mask, frame.serial, frame.elapsed);
    if (due > 1) {
        // A stalled frame can mature several hits. The native tail handles
        // the last call on the game's stack, exactly as with a single hit.
        *reinterpret_cast<uint8_t*>(c.r14 + target::layout::judgment_feedback_active) = mask != 0;
        const auto wail = reinterpret_cast<void(__fastcall*)(uint32_t)>(at(p.autoplay_wail));
        for (unsigned i = 1; i < due; ++i)
            wail(static_cast<uint32_t>(c.rbx));
    }
    c.rax = mask | (due ? 1U << 15 : 0U);
    c.ip = block + save_shifted_queue;
}
} // namespace

AutoplayMode detect_autoplay(bool requested) {
    const auto& patches = target::get().autoplay_patches;
    // Detect an external patch by its complete instruction sequences. Short
    // NOP/branch edits alone can also occur in unrelated mods.
    const bool external = std::any_of(patches.begin(), patches.end(),
                                      [](const auto& p) { return p.after.length >= 7 && matches(p.address, p.after); });
    if (!requested && !external)
        return AutoplayMode::Off;
    for (const auto& p : patches) {
        if (!matches(p.address, external ? p.after : p.before)) {
            char message[144];
            std::snprintf(message, sizeof(message),
                          "incomplete or conflicting AUTOPLAY patch at %llX. No patches installed",
                          static_cast<unsigned long long>(p.address));
            throw std::runtime_error(message);
        }
    }
    return external ? AutoplayMode::External : AutoplayMode::BuiltIn;
}

InlineBridge prepare_autoplay_feedback(AutoplayMode mode) {
    const auto& p = target::get().autoplay_patches[target::autoplay_feedback_index];
    const auto& before = mode == AutoplayMode::BuiltIn ? p.before : p.after;
    // Install a single guarded replacement. Preserve the patch's native tail
    // at its linked address so its relative branches and call stay valid.
    target::Site entry{p.address, {}};
    entry.signature.length = mode == AutoplayMode::BuiltIn ? 6 : test_queue;
    std::copy_n(before.storage.data(), entry.signature.length, entry.signature.storage.data());
    if (!matches(p.address, before))
        throw std::runtime_error("AUTOPLAY Wailing block changed during initialization");
    auto bridge = prepare_inline_hook({&entry, autoplay_feedback});
    auto replacement = p.after.copy();
    std::copy_n(bridge.replacement.begin(), 5, replacement.begin());
    bridge.replacement = std::move(replacement);
    return bridge;
}
} // namespace gd
