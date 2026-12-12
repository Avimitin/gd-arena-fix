#include "startup.h"
#include "startup_fonts.h"
#include <cstring>

namespace gd::startup {
namespace {
namespace layout = target::layout::startup;
using LoadTexture = char(__fastcall*)(void*, const uint8_t*);
LoadTexture original_texture;

int number(uintptr_t address) {
    return *static_cast<int*>(at(address));
}

using Update = int64_t(__fastcall*)(void*, int, uintptr_t);
Update original_dispatch, original_session, original_data, original_network;
bool pump_enabled, early_pump_enabled, clock_enabled;
using Machine = int64_t(__fastcall*)(void*);
Machine original_machine;

int64_t __fastcall machine(void* owner) {
    const auto stage = target::get().startup_machine_stage;
    for (;;) {
        const int before = number(stage);
        const auto active = original_machine(owner);
        const int after = number(stage);
        if (!active || !machine_ready(before, after))
            return active;
        if (after == 5)
            prefetch_fonts();
    }
}

struct Pending {
    void* owner;
    uintptr_t arg;
    double start;
};
thread_local Pending pending{};

bool linked() {
    return reinterpret_cast<unsigned char(__fastcall*)()>(at(target::get().session_peer.address))() != 0;
}

// The session screen sends the settings request on 1 -> 3. Its remaining
// work is a countdown. Keep calling it once per boot update while the native
// dispatcher also runs the reader, data requests and local resource loading.
int64_t __fastcall session(void* owner, int mode, uintptr_t arg) {
    const auto& p = target::get();
    const int before = number(p.boot_session_state);
    const auto active = original_session(owner, mode, arg);
    if (active && owner && before == 1 &&
        can_overlap(mode, number(p.boot_index), before, number(p.boot_session_state), linked())) {
        pending = {owner, arg, seconds()};
        log("Fast startup: session settings sent, overlapping local boot");
        return 0;
    }
    return active;
}

bool session_active(int mode) {
    const auto& p = target::get();
    if (clock_enabled && number(p.boot_session_state) == 3)
        *static_cast<int*>(at(p.boot_session_age)) = session_age(seconds() - pending.start);
    auto active = original_session(pending.owner, mode, pending.arg);
    // State 4 only reports completion. Consume it on the same update.
    if (active && number(p.boot_session_state) == 4)
        active = original_session(pending.owner, mode, pending.arg);
    return active != 0;
}

void service_resources(const target::Profile& p, bool early);

int64_t __fastcall dispatch(void* owner, int mode, uintptr_t arg) {
    const auto& p = target::get();
    if (pending.owner) {
        const int index = number(p.boot_index);
        if (mode != 1 || index < 5 || index > 8) {
            pending = {};
        } else if (!session_active(mode)) {
            log("Fast startup: session wait finished after %.3f s", seconds() - pending.start);
            pending = {};
        } else if (linked()) {
            // A partner appeared during the countdown. Hold further startup
            // progress while the outer session manager continues to run.
            return 1;
        }
    }
    const auto active = original_dispatch(owner, mode, arg);
    // The e-amusement screen loads its artwork through the same queue.
    // Stay in state zero and leave the network handler itself alone.
    if (active && mode == 1 && early_pump_enabled && number(p.boot_index) == 2 && !number(p.eamuse_phase))
        service_resources(p, true);
    return active;
}

int64_t __fastcall network(void* owner, int mode, uintptr_t arg) {
    const auto& p = target::get();
    if (mode != 1 || number(p.boot_index) != 6)
        return original_network(owner, mode, arg);
    for (;;) {
        const int before = number(p.network_phase);
        const auto active = original_network(owner, mode, arg);
        if (!active || !network_ready(before, number(p.network_phase)))
            return active;
    }
}

template <class T> T read(const uint8_t* p, size_t offset) {
    T value;
    std::memcpy(&value, p + offset, sizeof(value));
    return value;
}

void service_resources(const target::Profile& p, bool early) {
    const int phase = early ? 0 : number(p.startup_group_phase);
    auto queue = static_cast<const uint8_t**>(at(p.startup_queue));
    const auto initial = *queue;
    if (!initial)
        return;
    const auto inspect = [&]() -> QueueState {
        const bool changed = early ? number(p.eamuse_phase) != 0 || number(p.boot_index) != 2
                                   : number(p.startup_phase) != 3 || number(p.startup_group_phase) != phase;
        if (*queue != initial || changed || initial[0] || read<int>(initial, layout::queue_error))
            return {.blocked = true};
        const auto head = read<uint16_t>(initial, layout::queue_head);
        const auto tail = read<uint16_t>(initial, layout::queue_tail);
        const auto step = read<uint16_t>(initial, layout::queue_step);
        const bool busy = *static_cast<uint8_t*>(at(p.queue_events_busy)) != 0;
        return {head,
                tail,
                step,
                read<int16_t>(initial, layout::queue_index),
                number(p.group_state),
                number(p.group_index),
                head >= 32 || tail >= 32 || step > 5 || (head == tail && busy)};
    };
    using Work = int64_t(__fastcall*)();
    const auto service = [&] {
        reinterpret_cast<Work>(at(p.queue_service.address))();
        reinterpret_cast<Work>(at(p.queue_events.address))();
    };
    pump(phase, inspect, service, reinterpret_cast<Work>(at(p.group_update.address)), [] { Sleep(1); }, seconds);
}

int64_t __fastcall data(void* owner, int mode, uintptr_t arg) {
    const auto& p = target::get();
    if (mode != 1 || number(p.boot_index) != 8)
        return original_data(owner, mode, arg);
    // Phase 8 starts the game-mode session. Only the dispatcher can release it.
    const int before = number(p.startup_phase);
    if (pending.owner && before == 8)
        return 1;
    auto active = original_data(owner, mode, arg);
    if (!active || !pump_enabled)
        return active;
    // Database ready -> enqueue resources. Resource completion -> start
    // the native worker. Neither transition repeats a poll or enters phase 8.
    const int after = number(p.startup_phase);
    if ((before == 1 && after == 2) || (before == 3 && after == 6))
        active = original_data(owner, mode, arg);
    if (active && number(p.startup_phase) == 3)
        service_resources(p, false);
    return active;
}

char __fastcall load_texture(void* context, const uint8_t* item) {
    const auto& p = target::get();
    const auto load = [&] { return original_texture(context, item); };
    if (!item)
        return load();
    const auto name = reinterpret_cast<const char*>(item + layout::group_name);
    if (!batch_group(number(p.startup_phase), number(p.startup_group_phase), number(p.attract_state),
                     {name, strnlen(name, 32)}))
        return load();
    auto queue = static_cast<const uint8_t**>(at(p.startup_queue));
    const auto initial = *queue;
    const auto valid = [&] { return *queue == initial && read<int16_t>(initial, layout::queue_step) == 4; };
    if (!initial || !valid() || !read<uintptr_t>(item, layout::texture_table))
        return load();

    return batch(load, [&] { return read<int16_t>(initial, layout::queue_index); }, valid, seconds);
}

void file_retry(InlineContext& c) {
    // Replay mov ecx,300 / inc ebx. The open call, retry count and final
    // failure handling stay native, including on every other file path.
    const auto path = reinterpret_cast<const char*>(c.native_rsp() + layout::probe_path);
    c.rcx = retry_delay(*static_cast<int*>(at(target::get().startup_machine_stage)), uint32_t(c.rax),
                        {path, strnlen(path, 256)});
    c.rbx = uint32_t(c.rbx) + 1u;
    c.step32(uint32_t(c.rbx));
}

bool matches(uintptr_t address, const target::Bytes& bytes) {
    return std::memcmp(at(address), bytes.storage.data(), bytes.length) == 0;
}
} // namespace

bool configure(const target::Profile& p, std::vector<DiagnosticHook>& hooks, std::vector<InlineHook>& inline_hooks,
               std::vector<const target::Patch*>& patches) {
    // Decline the optional group before touching any code if the installation
    // differs. Successful registrations share the normal rollback transaction.
    for (auto site : {&p.startup_texture, &p.startup_probe_path, &p.startup_retry})
        if (!matches(site->address, site->signature))
            return false;
    for (auto patch : {&p.startup_reader_success, &p.startup_coin_delay})
        if (!matches(patch->address, patch->before))
            return false;
    hooks.push_back(bind_hook(p.startup_texture, reinterpret_cast<void*>(load_texture),
                              reinterpret_cast<void**>(&original_texture)));
    inline_hooks.push_back({&p.startup_retry, file_retry});
    patches.push_back(&p.startup_reader_success);
    patches.push_back(&p.startup_coin_delay);
    if (matches(p.boot_machine.address, p.boot_machine.signature) &&
        matches(p.machine_delay.address, p.machine_delay.before)) {
        hooks.push_back(
            bind_hook(p.boot_machine, reinterpret_cast<void*>(machine), reinterpret_cast<void**>(&original_machine)));
        patches.push_back(&p.machine_delay);
    } else {
        log("Fast startup: native machine timing retained (signature mismatch)");
    }
    if (matches(p.boot_dispatch.address, p.boot_dispatch.signature) &&
        matches(p.boot_session.address, p.boot_session.signature) &&
        matches(p.boot_data.address, p.boot_data.signature) &&
        matches(p.session_peer.address, p.session_peer.signature)) {
        clock_enabled = matches(p.boot_session_clock.address, p.boot_session_clock.signature);
        pump_enabled = matches(p.queue_service.address, p.queue_service.signature) &&
                       matches(p.queue_events.address, p.queue_events.signature) &&
                       matches(p.group_update.address, p.group_update.signature);
        early_pump_enabled = pump_enabled && matches(p.boot_eamuse.address, p.boot_eamuse.signature);
        const bool requests = matches(p.boot_network.address, p.boot_network.signature);
        log("Fast startup: resource pump=%d early assets=%d elapsed session=%d network transitions=%d", pump_enabled,
            early_pump_enabled, clock_enabled, requests);
        if (requests)
            hooks.push_back(bind_hook(p.boot_network, reinterpret_cast<void*>(network),
                                      reinterpret_cast<void**>(&original_network)));
        hooks.push_back(bind_hook(p.boot_dispatch, reinterpret_cast<void*>(dispatch),
                                  reinterpret_cast<void**>(&original_dispatch)));
        hooks.push_back(
            bind_hook(p.boot_session, reinterpret_cast<void*>(session), reinterpret_cast<void**>(&original_session)));
        hooks.push_back(
            bind_hook(p.boot_data, reinterpret_cast<void*>(data), reinterpret_cast<void**>(&original_data)));
    } else {
        log("Fast startup: native session order retained (signature mismatch)");
    }
    if (matches(p.startup_fonts.address, p.startup_fonts.signature) &&
        matches(p.glyph_measure.address, p.glyph_measure.signature) &&
        matches(p.glyph_draw.address, p.glyph_draw.signature) &&
        import_slot(game, "GetGlyphOutlineA") == at(p.glyph_import))
        configure_fonts(p, hooks, inline_hooks);
    else
        log("Fast startup: glyph cache disabled (signature mismatch)");
    return true;
}
} // namespace gd::startup
