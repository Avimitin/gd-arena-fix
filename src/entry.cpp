#include "config.h"
#include "frame_profile.h"
#include "guitar_two_player.h"
#include "mod.h"
#include "navigation.h"
#include "routing.h"
#include <atomic>
#include <cstring>
#include <intrin.h>
#include <mutex>
#include <stdexcept>

#define WHEN(c, ...) ((void)((c) && ((__VA_ARGS__), 1)))

namespace gd {
constexpr unsigned window_query_ordinal = 234;
static HRESULT(WINAPI* original_create)(UINT, IDirect3D9Ex**) = nullptr;
static int64_t(WINAPI* original_window_query)(void*, const char*) = nullptr;
static void **create_slot = nullptr, **window_slot = nullptr;
static bool active = false, routing_ready = false;
static std::once_flag initialization;

static constexpr auto verify_window_call = [](uintptr_t call_va, uintptr_t ret_va, const target::Site& br,
                                              const char* what) {
    const auto* call = static_cast<const uint8_t*>(at(call_va));
    int32_t off = 0;
    memcpy(&off, call + 2, 4);
    const char* err = ret_va != call_va + 6                  ? " return address mismatch"
                      : (call[0] != 0xff || call[1] != 0x15) ? " is not an indirect call"
                      : (reinterpret_cast<uintptr_t>(call + 6) + off != reinterpret_cast<uintptr_t>(window_slot))
                          ? " does not use the option query import"
                      : memcmp(at(br.address), br.signature.storage.data(), br.signature.length)
                          ? " guard instructions changed"
                          : nullptr;
    WHEN(err, throw std::runtime_error(std::string("routed -WINDOW ") + what + err));
};
static constexpr auto disable = [] {
    WHEN(create_slot && original_create, write_memory(create_slot, &original_create, sizeof(original_create)));
    WHEN(window_slot && original_window_query,
         write_memory(window_slot, &original_window_query, sizeof(original_window_query)));
    routing::clear_window_option(), active = routing_ready = false;
};
static constexpr auto ini_path = [](wchar_t (&ini)[MAX_PATH]) {
    const DWORD sz = GetModuleFileNameW(self, ini, MAX_PATH);
    auto* dot = (sz && sz < MAX_PATH) ? wcsrchr(ini, L'.') : nullptr;
    return dot && dot - ini + 5 <= MAX_PATH && (*dot = 0, wcscat_s(ini, L".ini") == 0);
};
void initialize() {
    wchar_t ini[MAX_PATH];
    WHEN(!ini_path(ini), throw std::runtime_error("cannot locate DLL configuration"));
    WHEN(!routing::load(ini),
         throw std::runtime_error("output routing configuration rejected: " + routing::last_error()));
    if (!routing::config().enabled)
        return disable();
    config = read_config(ini), config.profile_notes = profile::requested(ini);
    WHEN(!routing::requested(), config.disable_live2d = config.disable_side_compositing = false);
    log("Config file: %ls; requested output %ux%u @ %u Hz", ini, config.width, config.height, config.refresh);
    WHEN(!valid_config(config),
         throw std::runtime_error("unsupported settings (1280x720, 1920x1080, 2560x1440 or 3840x2160; Refresh >= 60)"));
    WHEN(config.animation_timing > 2, throw std::runtime_error("AnimationTiming must be 0, 1 or 2"));
    WHEN(!validate_game(game),
         throw std::runtime_error("unrecognized gdxg.dll build or modified PE layout/AVS entry points"));
    const auto& p = target::get();
    auto match = [](const target::Site& s) {
        return !memcmp(at(s.address), s.signature.storage.data(), s.signature.length);
    };
    WHEN(config.keyboard_navigation, !match(p.routing.input_wndproc)
                                         ? (log("Keyboard navigation unavailable: native input handler differs"),
                                            config.keyboard_navigation = false)
                                         : (log("Single-monitor keyboard navigation enabled"), true));
    if (read_setting(L"ExperimentalGuitar2P", 0, ini) == 1 && (!config.keyboard_navigation || !match(p.keypad_poll))) {
        config.guitar_two_player = false;
        log("WARNING: Guitar 2P disabled. Keyboard Navigation and the native keypad hook are required.");
    }
    WHEN(!match(p.font_projection_constants),
         throw std::runtime_error("font projection signature mismatch; native rendering cannot initialize"));
    std::vector<ExtraHook> extra;
    WHEN(config.keyboard_navigation, match(p.keypad_poll)
                                         ? extra.push_back(navigation::keypad_hook())
                                         : log("PC numpad fallback unavailable: keypad polling function differs"));
    if (routing::requested()) {
        const auto& rp = p.routing;
        WHEN(rp.window_query_ordinal != window_query_ordinal ||
                 import_ordinal(game, "avs2-core.dll", window_query_ordinal) != window_slot ||
                 window_slot != reinterpret_cast<void**>(at(rp.window_query_import)),
             throw std::runtime_error("avs2 option query import moved; routed -WINDOW bootstrap cannot be verified"));
        WHEN(memcmp(at(rp.window_literal), "-WINDOW", 8) != 0,
             throw std::runtime_error("native -WINDOW literal mismatch; routed mode cannot be verified"));
        verify_window_call(rp.window_topology_call, rp.window_topology_return, rp.window_topology_branch, "topology");
        verify_window_call(rp.window_style_call, rp.window_style_return, rp.window_style_branch, "window style");
        routing::configure_window_option(rp.window_literal, rp.window_topology_return, rp.window_style_return);
        for (const auto& req : routing::hook_requests())
            extra.push_back({req.target, req.replacement, req.original});
        log("Routed -WINDOW bootstrap: query slot %p literal %p sites %p/%p", window_slot, at(rp.window_literal),
            at(rp.window_topology_return), at(rp.window_style_return));
    }
    log("gd-arena-fix 0.1.25-beta.1: %ux%u @ %u Hz; native main rendering", config.width, config.height,
        config.refresh);
    set_transaction_hooks(std::move(extra)), install_timing_and_present();
    WHEN(routing::requested(), (routing::on_hooks_enabled(), routing_ready = true));
    HMODULE pinned = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                       reinterpret_cast<LPCWSTR>(&initialize), &pinned);
    WHEN(config.profile_notes, profile::arm(ini)), active = true;
    log("Hooks installed. Main logical coordinates: 3840x2160; render target: %ux%u. Runtime gameplay validation is "
        "required.",
        config.width, config.height);
}
static constexpr auto ensure_initialized = [] {
    std::call_once(initialization, [] {
        try {
            initialize();
        } catch (const std::exception& e) {
            log("DISABLED: %s", e.what()), disable();
        } catch (...) {
            log("DISABLED: unknown initialization failure"), disable();
        }
    });
};
static constexpr auto window_query = +[](void* obj, const char* name) -> int64_t {
    return (routing::image_contains(name) &&
            (ensure_initialized(),
             active && routing_ready &&
                 routing::authorize_window_option(name, reinterpret_cast<uintptr_t>(_ReturnAddress()))))
               ? 1
               : original_window_query(obj, name);
};
static constexpr auto create9ex = +[](UINT ver, IDirect3D9Ex** out) -> HRESULT {
    ensure_initialized();
    const HRESULT hr = original_create(ver, out);
    return WHEN(active && SUCCEEDED(hr) && out && *out, wrap_factory(*out)), hr;
};
bool bootstrap(HMODULE mod) {
    self = mod, game = GetModuleHandleW(L"gdxg.dll");
    if (!game)
        return OutputDebugStringA("gd-arena-fix: gdxg.dll is not loaded; use -k, not -z.\n"), true;
    if (!(create_slot = import_slot(game, "Direct3DCreate9Ex")))
        return true;
    original_create = reinterpret_cast<decltype(original_create)>(*create_slot);
    auto hook = +create9ex;
    if (!write_memory(create_slot, &hook, sizeof(hook)))
        return false;
    if ((window_slot = import_ordinal(game, "avs2-core.dll", window_query_ordinal)) != nullptr) {
        original_window_query = reinterpret_cast<decltype(original_window_query)>(*window_slot);
        auto opt_hook = +window_query;
        if (!write_memory(window_slot, &opt_hook, sizeof(opt_hook)))
            return write_memory(create_slot, &original_create, sizeof(original_create)), false;
    }
    return true;
}
} // namespace gd
#undef WHEN
BOOL WINAPI DllMain(HINSTANCE mod, DWORD reason, LPVOID) {
    return reason != DLL_PROCESS_ATTACH || gd::bootstrap(mod) ? TRUE : FALSE;
}
extern "C" __declspec(dllexport) int __cdecl spice_sdk_entry_point(gd::guitar::SdkInit init) {
    wchar_t ini[MAX_PATH];
    return (!gd::ini_path(ini) || !gd::read_guitar_two_player(ini)) ? 0 : gd::guitar::connect(init);
}
