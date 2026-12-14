#include "frame_profile.h"
#include "guitar_input.h"
#include "mod.h"
#include "config.h"
#include "navigation.h"
#include "routing.h"
#include "routing_bootstrap.h"
#include <atomic>
#include <cstring>
#include <intrin.h>
#include <mutex>
#include <stdexcept>

namespace gd {
using Create9Ex = HRESULT(WINAPI*)(UINT, IDirect3D9Ex**);
using WindowQuery = int64_t(WINAPI*)(void*, const char*);
// avs2-core option query used by the native -WINDOW branch and the window-style
// branch. The export is imported by ordinal; only the exact "-WINDOW" literal
// answered from the two verified call sites is overridden.
constexpr unsigned window_query_ordinal = 234;
constexpr char window_option[] = "-WINDOW";
static Create9Ex original_create = nullptr;
static WindowQuery original_window_query = nullptr;
static void** create_slot = nullptr;
static void** window_slot = nullptr;
static bool active = false, routing_ready = false;
static std::once_flag initialization;

static void verify_window_call(const target::Profile& profile, uintptr_t call_va, uintptr_t return_va,
                               const target::Site& branch, const char* what) {
    if (return_va != call_va + 6)
        throw std::runtime_error(std::string("routed -WINDOW ") + what + " return address mismatch");
    const auto* call = static_cast<const uint8_t*>(at(call_va));
    if (call[0] != 0xff || call[1] != 0x15)
        throw std::runtime_error(std::string("routed -WINDOW ") + what + " is not an indirect call");
    int32_t offset = 0;
    std::memcpy(&offset, call + 2, sizeof(offset));
    if (reinterpret_cast<uintptr_t>(call + 6) + offset != reinterpret_cast<uintptr_t>(window_slot))
        throw std::runtime_error(std::string("routed -WINDOW ") + what + " does not use the option query import");
    if (std::memcmp(at(branch.address), branch.signature.storage.data(), branch.signature.length) != 0)
        throw std::runtime_error(std::string("routed -WINDOW ") + what + " guard instructions changed");
    (void)profile;
}
static void disable();
static bool ini_path(wchar_t (&ini)[MAX_PATH]) {
    const DWORD size = GetModuleFileNameW(self, ini, MAX_PATH);
    if (!size || size >= MAX_PATH)
        return false;
    auto* dot = wcsrchr(ini, L'.');
    if (!dot || dot - ini + std::size(L".ini") > MAX_PATH)
        return false;
    *dot = 0;
    return wcscat_s(ini, L".ini") == 0;
}
void initialize() {
    wchar_t ini[MAX_PATH];
    if (!ini_path(ini))
        throw std::runtime_error("cannot locate DLL configuration");
    if (!routing::load(ini))
        throw std::runtime_error("output routing configuration rejected: " + routing::last_error());
    if (!routing::config().enabled) {
        disable();
        return;
    }
    config = read_config(ini);
    config.profile_notes = profile::requested(ini);
    // Spice-managed output keeps the native side and touch sources available to its overlay.
    if (!routing::requested()) {
        config.disable_live2d = false;
        config.disable_side_compositing = false;
    }
    log("Config file: %ls; requested output %ux%u @ %u Hz", ini, config.width, config.height, config.refresh);
    if (!valid_config(config))
        throw std::runtime_error("unsupported settings (1280x720, 1920x1080, 2560x1440 or 3840x2160; Refresh >= 60)");
    if (config.animation_timing > 2)
        throw std::runtime_error("AnimationTiming must be 0, 1 or 2");
    if (!validate_game(game))
        throw std::runtime_error("unrecognized gdxg.dll build or modified PE layout/AVS entry points");
    const auto& profile = target::get();
    if (config.keyboard_navigation) {
        const auto& handler = profile.routing.input_wndproc;
        if (std::memcmp(at(handler.address), handler.signature.storage.data(), handler.signature.length) != 0) {
            log("Keyboard navigation unavailable: native input handler differs");
            config.keyboard_navigation = false;
        } else {
            log("Single-monitor keyboard navigation enabled");
        }
    }
    const auto& site = profile.font_projection_constants;
    if (std::memcmp(at(site.address), site.signature.storage.data(), site.signature.length) != 0)
        throw std::runtime_error("font projection signature mismatch; native rendering cannot initialize");
    std::vector<ExtraHook> extra_hooks;
    if (config.keyboard_navigation) {
        const auto& poll = profile.keypad_poll;
        if (std::memcmp(at(poll.address), poll.signature.storage.data(), poll.signature.length) == 0)
            extra_hooks.push_back(navigation::keypad_hook());
        else
            log("PC numpad fallback unavailable: keypad polling function differs");
    }
    if (routing::requested()) {
        // Every routed guard is verified before any other patch is applied, so
        // a mismatch fails the whole mod transaction instead of leaving timing
        // patches installed without routing.
        const auto& routing_profile = profile.routing;
        if (routing_profile.window_query_ordinal != window_query_ordinal ||
            import_ordinal(game, "avs2-core.dll", window_query_ordinal) != window_slot ||
            window_slot != reinterpret_cast<void**>(at(routing_profile.window_query_import)))
            throw std::runtime_error("avs2 option query import moved; routed -WINDOW bootstrap cannot be verified");
        if (std::memcmp(at(routing_profile.window_literal), window_option, sizeof(window_option)) != 0)
            throw std::runtime_error("native -WINDOW literal mismatch; routed mode cannot be verified");
        verify_window_call(profile, routing_profile.window_topology_call, routing_profile.window_topology_return,
                           routing_profile.window_topology_branch, "topology");
        verify_window_call(profile, routing_profile.window_style_call, routing_profile.window_style_return,
                           routing_profile.window_style_branch, "window style");
        routing::configure_window_option(routing_profile.window_literal, routing_profile.window_topology_return,
                                         routing_profile.window_style_return);
        for (const auto& request : routing::hook_requests())
            extra_hooks.push_back({request.target, request.replacement, request.original});
        log("Routed -WINDOW bootstrap: query slot %p literal %p sites %p/%p", window_slot,
            at(routing_profile.window_literal), at(routing_profile.window_topology_return),
            at(routing_profile.window_style_return));
    }
    log("gd-arena-fix 0.1.21-beta.2: %ux%u @ %u Hz; native main rendering", config.width, config.height,
        config.refresh);
    set_transaction_hooks(std::move(extra_hooks));
    install_timing_and_present();
    if (routing::requested()) {
        routing::on_hooks_enabled();
        routing_ready = true;
    }
    // No hot unload: COM tables and trampolines must remain valid for process life.
    HMODULE pinned = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                       reinterpret_cast<LPCWSTR>(&initialize), &pinned);
    if (config.profile_notes)
        profile::arm(ini);
    active = true;
    log("Hooks installed. Main logical coordinates: 3840x2160; render target: %ux%u. Runtime gameplay validation is "
        "required.",
        config.width, config.height);
}
static void disable() {
    // Both bootstrap slots must return to their native implementations so a
    // failed transaction leaves the game exactly as it started.
    if (create_slot && original_create)
        write_memory(create_slot, &original_create, sizeof(original_create));
    if (window_slot && original_window_query)
        write_memory(window_slot, &original_window_query, sizeof(original_window_query));
    routing::clear_window_option();
    active = false;
    routing_ready = false;
}
static void ensure_initialized() {
    std::call_once(initialization, [] {
        try {
            initialize();
        } catch (const std::exception& e) {
            log("DISABLED: %s", e.what());
            disable();
        } catch (...) {
            log("DISABLED: unknown initialization failure");
            disable();
        }
    });
}
static int64_t WINAPI window_query(void* object, const char* name) {
    // Cheap, safe candidate test: the option name must live in the game image.
    // The exact literal and return-site comparison happens after initialization
    // through relocated addresses; no caller pointer is ever dereferenced.
    if (routing::image_contains(name)) {
        ensure_initialized();
        if (active && routing_ready &&
            routing::authorize_window_option(name, reinterpret_cast<uintptr_t>(_ReturnAddress())))
            return 1;
    }
    return original_window_query(object, name);
}
static HRESULT WINAPI create9ex(UINT version, IDirect3D9Ex** output) {
    ensure_initialized();
    HRESULT hr = original_create(version, output);
    if (active && SUCCEEDED(hr) && output && *output)
        wrap_factory(*output);
    return hr;
}
bool bootstrap(HMODULE module) {
    self = module;
    game = GetModuleHandleW(L"gdxg.dll");
    if (!game) {
        OutputDebugStringA("gd-arena-fix: gdxg.dll is not loaded; use -k, not -z.\n");
        return true;
    }
    create_slot = import_slot(game, "Direct3DCreate9Ex");
    if (!create_slot)
        return true;
    original_create = reinterpret_cast<Create9Ex>(*create_slot);
    auto hook = &create9ex;
    // Only these pointer swaps occur under loader lock. Profile selection,
    // allocation, logging and MinHook initialization wait for the first D3D or option call.
    if (!write_memory(create_slot, &hook, sizeof(hook)))
        return false;
    window_slot = import_ordinal(game, "avs2-core.dll", window_query_ordinal);
    if (window_slot) {
        original_window_query = reinterpret_cast<WindowQuery>(*window_slot);
        auto option_hook = &window_query;
        if (!write_memory(window_slot, &option_hook, sizeof(option_hook))) {
            write_memory(create_slot, &original_create, sizeof(original_create));
            return false;
        }
    }
    return true;
}
} // namespace gd
BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH)
        return gd::bootstrap(module) ? TRUE : FALSE;
    return TRUE;
}

extern "C" __declspec(dllexport) int __cdecl spice_sdk_entry_point(gd::guitar::SdkInit init) {
    // Spice can call this before the first graphics or option callback.
    // Read the same opt-in without triggering full game initialization.
    wchar_t ini[MAX_PATH];
    if (!gd::ini_path(ini) || !gd::read_guitar_two_player(ini))
        return 0;
    return gd::guitar::connect(init);
}
