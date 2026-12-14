#include "../src/mod.h"
#include "../src/routing.h"
#include "../src/routing_input.h"
#include "../src/routing_present.h"
#include "../src/routing_exclusive.h"
#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>
#include <windowsx.h>

namespace {
void check(bool condition, const char* text) {
    if (!condition)
        throw std::runtime_error(text);
}
std::wstring temporary_ini() {
    wchar_t directory[MAX_PATH]{}, path[MAX_PATH]{};
    check(GetTempPathW(MAX_PATH, directory) > 0, "temporary directory");
    check(GetTempFileNameW(directory, L"gdo", 0, path) != 0, "temporary INI");
    return path;
}
void write_value(const std::wstring& path, const wchar_t* section, const wchar_t* key, const std::wstring& value) {
    check(WritePrivateProfileStringW(section, key, value.c_str(), path.c_str()) != FALSE, "write temporary INI");
}
struct File {
    std::wstring path;
    ~File() {
        if (!path.empty())
            DeleteFileW(path.c_str());
    }
};
struct Env {
    std::wstring name;
    bool had = false;
    std::wstring previous;
    Env(std::wstring n, const wchar_t* value) : name(std::move(n)) {
        const DWORD required = GetEnvironmentVariableW(name.c_str(), nullptr, 0);
        if (required) {
            std::vector<wchar_t> buffer(required);
            if (GetEnvironmentVariableW(name.c_str(), buffer.data(), required))
                previous.assign(buffer.data());
            had = true;
        }
        SetEnvironmentVariableW(name.c_str(), value);
    }
    ~Env() {
        SetEnvironmentVariableW(name.c_str(), had ? previous.c_str() : nullptr);
    }
};
void expect_rejected(const wchar_t* section, const wchar_t* key, const wchar_t* value, const char* what) {
    File file{temporary_ini()};
    write_value(file.path, L"outputs", L"Enabled", L"1");
    write_value(file.path, L"outputs", L"MissingMonitor", L"disable");
    write_value(file.path, L"output.main", L"Enabled", L"1");
    write_value(file.path, L"output.main", L"Monitor", L"primary");
    write_value(file.path, section, key, value);
    gd::routing::Config config;
    std::string error;
    check(!gd::routing::parse_config(file.path.c_str(), config, error), what);
    check(!error.empty(), "rejected configuration explains itself");
}
void parse_test() {
    {
        File file{temporary_ini()};
        write_value(file.path, L"outputs", L"Enabled", L"1");
        write_value(file.path, L"output.main", L"Enabled", L"1");
        write_value(file.path, L"output.main", L"Monitor", L"primary");
        write_value(file.path, L"output.main", L"Mode", L"exclusive");
        write_value(file.path, L"output.main", L"Refresh", L"144");
        gd::routing::Config config;
        std::string error;
        check(gd::routing::parse_config(file.path.c_str(), config, error), "exclusive config parses");
        check(config.routes[0].mode == gd::routing::OutputMode::Exclusive && config.routes[0].refresh == 144,
              "exclusive display refresh is independent of game timing");
        write_value(file.path, L"output.main", L"X", L"1");
        check(!gd::routing::parse_config(file.path.c_str(), config, error), "exclusive rejects offsets");
        write_value(file.path, L"output.main", L"X", L"0");
        write_value(file.path, L"output.main", L"Refresh", L"1001");
        check(!gd::routing::parse_config(file.path.c_str(), config, error), "exclusive rejects invalid refresh");
        write_value(file.path, L"output.main", L"Mode", L"borderless");
        check(gd::routing::parse_config(file.path.c_str(), config, error), "borderless refresh key is inert");
        write_value(file.path, L"output.main", L"Mode", L"fullscreen-ish");
        check(!gd::routing::parse_config(file.path.c_str(), config, error), "unknown mode rejected");
        write_value(file.path, L"outputs", L"CustomRouting", L"0");
        check(gd::routing::load(file.path.c_str()) && gd::routing::config().enabled && !gd::routing::requested(),
              "Spice2x ownership leaves plugin active and ignores invalid saved routes");
        write_value(file.path, L"outputs", L"CustomRouting", L"invalid");
        check(!gd::routing::load(file.path.c_str()), "invalid routing switch rejected");
        write_value(file.path, L"outputs", L"CustomRouting", L"1");
        write_value(file.path, L"output.main", L"Enabled", L"0");
        check(gd::routing::parse_config(file.path.c_str(), config, error), "disabled exclusive keys inert");
    }
    {
        File file{temporary_ini()};
        gd::routing::Config config;
        std::string error;
        check(gd::routing::parse_config(file.path.c_str(), config, error), "empty INI parses");
        check(!config.enabled && !config.routes[0].enabled, "routing and routes default to disabled");
    }
    {
        // Legacy mode keeps every new-mode key inert, including malformed ones.
        File file{temporary_ini()};
        write_value(file.path, L"outputs", L"Enabled", L"0");
        write_value(file.path, L"outputs", L"MissingMonitor", L"nonsense");
        write_value(file.path, L"output.main", L"Enabled", L"maybe");
        write_value(file.path, L"output.main", L"Width", L"junk");
        gd::routing::Config config;
        std::string error;
        check(gd::routing::parse_config(file.path.c_str(), config, error), "legacy mode does not validate new keys");
        check(!config.enabled, "legacy mode stays off");
    }
    {
        File file{temporary_ini()};
        gd::routing::Config config;
        std::string error;
        write_value(file.path, L"outputs", L"Enabled", L"1");
        write_value(file.path, L"outputs", L"MissingMonitor", L"primary");
        write_value(file.path, L"output.main", L"Enabled", L"1");
        write_value(file.path, L"output.main", L"Monitor", L"\\\\.\\DISPLAY2");
        write_value(file.path, L"output.main", L"X", L"-120");
        write_value(file.path, L"output.main", L"Y", L"+40");
        write_value(file.path, L"output.main", L"Width", L"960");
        write_value(file.path, L"output.main", L"Height", L"1080");
        write_value(file.path, L"output.main", L"Fit", L"stretch");
        write_value(file.path, L"output.main", L"Unknown", L"1");
        write_value(file.path, L"output.touch", L"Enabled", L"1");
        write_value(file.path, L"output.touch", L"Monitor",
                    L"\\\\?\\DISPLAY#GSM5B08#5&1a2b&0&UID4352#{e6f07b5f-ee97-4a90-b076-33f57bf4eaa7}");
        write_value(file.path, L"output.touch", L"Width", L"0");
        write_value(file.path, L"output.touch", L"Height", L"0");
        check(gd::routing::parse_config(file.path.c_str(), config, error), "valid configuration parses");
        check(config.enabled && config.missing_monitor_primary, "outputs section applied");
        check(config.routes[0].enabled && config.routes[0].monitor == L"\\\\.\\DISPLAY2", "device selector kept");
        check(config.routes[0].x == -120 && config.routes[0].y == 40, "signed offsets kept");
        check(config.routes[0].width == 960 && config.routes[0].height == 1080 && config.routes[0].stretch,
              "explicit rectangle and fit kept");
        check(config.routes[3].enabled && config.routes[3].width == 0 && config.routes[3].height == 0,
              "zero size pair means the monitor extent");
        check(!config.routes[1].enabled && !config.routes[2].enabled, "unlisted routes stay disabled");
    }
    {
        // Per-side RenderLive2D: strict 0/1, absent means enabled.
        File file{temporary_ini()};
        write_value(file.path, L"outputs", L"Enabled", L"1");
        write_value(file.path, L"output.left", L"Enabled", L"1");
        write_value(file.path, L"output.left", L"Monitor", L"primary");
        write_value(file.path, L"output.left", L"RenderLive2D", L"0");
        write_value(file.path, L"output.right", L"Enabled", L"1");
        write_value(file.path, L"output.right", L"Monitor", L"primary");
        gd::routing::Config config;
        std::string error;
        check(gd::routing::parse_config(file.path.c_str(), config, error), "per-side render key parses");
        check(!config.routes[1].render_live2d, "RenderLive2D=0 is kept for the left route");
        check(config.routes[2].render_live2d, "absent RenderLive2D means enabled");
    }
    {
        // A malformed value is rejected instead of defaulted.
        for (const wchar_t* value : {L"", L"true", L"2", L"01"}) {
            File file{temporary_ini()};
            write_value(file.path, L"outputs", L"Enabled", L"1");
            write_value(file.path, L"output.left", L"Enabled", L"1");
            write_value(file.path, L"output.left", L"Monitor", L"primary");
            write_value(file.path, L"output.left", L"RenderLive2D", value);
            gd::routing::Config config;
            std::string error;
            check(!gd::routing::parse_config(file.path.c_str(), config, error), "malformed RenderLive2D is rejected");
        }
    }
    {
        // Inert while the route is off: a malformed value must not reject the file.
        File file{temporary_ini()};
        write_value(file.path, L"outputs", L"Enabled", L"1");
        write_value(file.path, L"output.left", L"Enabled", L"0");
        write_value(file.path, L"output.left", L"RenderLive2D", L"junk");
        gd::routing::Config config;
        std::string error;
        check(gd::routing::parse_config(file.path.c_str(), config, error), "disabled route keeps the key inert");
        check(config.routes[1].render_live2d, "disabled route keeps the enabled default");
    }
    {
        File file{temporary_ini()};
        write_value(file.path, L"outputs", L"Enabled", L"0");
        write_value(file.path, L"outputs", L"MissingMonitor", L"disable");
        write_value(file.path, L"output.left", L"Enabled", L"1");
        write_value(file.path, L"output.left", L"Monitor", L"primary");
        write_value(file.path, L"output.left", L"Width", L"320");
        write_value(file.path, L"output.left", L"Height", L"240");
        Env enabled(L"GDMOD_Outputs_Enabled", L"1");
        Env width(L"GDMOD_OutputLeft_Width", L"640");
        Env height(L"GDMOD_OutputLeft_Height", L"480");
        gd::routing::Config config;
        std::string error;
        check(gd::routing::parse_config(file.path.c_str(), config, error), "environment overrides parse");
        check(config.enabled, "environment enables routing");
        check(config.routes[1].width == 640 && config.routes[1].height == 480, "environment geometry overrides INI");
    }
    {
        File file{temporary_ini()};
        write_value(file.path, L"outputs", L"Enabled", L"1");
        write_value(file.path, L"outputs", L"MissingMonitor", L"disable");
        write_value(file.path, L"output.right", L"Enabled", L"1");
        write_value(file.path, L"output.right", L"Monitor", L"primary");
        write_value(file.path, L"output.right", L"Width", L"100");
        write_value(file.path, L"output.right", L"Height", L"0");
        gd::routing::Config config;
        std::string error;
        check(!gd::routing::parse_config(file.path.c_str(), config, error), "half-zero size pair is rejected");
    }
    {
        // Disabled routes keep inert values.
        File file{temporary_ini()};
        write_value(file.path, L"outputs", L"Enabled", L"1");
        write_value(file.path, L"outputs", L"MissingMonitor", L"disable");
        write_value(file.path, L"output.left", L"Enabled", L"0");
        write_value(file.path, L"output.left", L"Monitor", L"nonsense");
        write_value(file.path, L"output.left", L"Width", L"junk");
        gd::routing::Config config;
        std::string error;
        check(gd::routing::parse_config(file.path.c_str(), config, error), "disabled route values are inert");
    }
    {
        File file{temporary_ini()};
        write_value(file.path, L"outputs", L"Enabled", L"1");
        write_value(file.path, L"outputs", L"MissingMonitor", L"disable");
        write_value(file.path, L"output.main", L"Enabled", L"1");
        gd::routing::Config config;
        std::string error;
        check(!gd::routing::parse_config(file.path.c_str(), config, error), "enabled route without selector fails");
    }
    // Empty values are rejected, not treated as absent.
    expect_rejected(L"outputs", L"Enabled", L"", "empty outputs.Enabled is rejected");
    expect_rejected(L"outputs", L"MissingMonitor", L"", "empty MissingMonitor is rejected");
    expect_rejected(L"output.main", L"Monitor", L"", "empty selector is rejected");
    expect_rejected(L"output.main", L"Width", L"", "empty width is rejected");
    expect_rejected(L"output.main", L"Fit", L"", "empty fit is rejected");
    expect_rejected(L"outputs", L"Enabled", L"2", "non 0/1 enabled flag is rejected");
    expect_rejected(L"outputs", L"MissingMonitor", L"bogus", "unknown missing-monitor policy is rejected");
    expect_rejected(L"output.main", L"X", L"abc", "non numeric offset is rejected");
    expect_rejected(L"output.main", L"Fit", L"fill", "unknown fit is rejected");
    expect_rejected(L"output.main", L"Monitor", L"nonsense", "unknown selector is rejected");
    expect_rejected(L"output.main", L"Monitor", L"\\\\.\\DISPLAY", "truncated device selector is rejected");
    expect_rejected(L"output.main", L"Width", L"16385", "width above the range is rejected");
    expect_rejected(L"output.main", L"Width", L"99999999999", "overflowing width is rejected");
    expect_rejected(L"output.main", L"X", L"-65537", "offset out of range is rejected");
    expect_rejected(L"output.main", L"Enabled", L"", "explicit empty route flag is rejected");
    {
        File file{temporary_ini()};
        write_value(file.path, L"outputs", L"Enabled", L"1");
        write_value(file.path, L"outputs", L"MissingMonitor", L"disable");
        write_value(file.path, L"output.main", L"Enabled", L"1");
        write_value(file.path, L"output.main", L"Monitor", L"primary");
        write_value(file.path, L"output.main", L"Monitor", L"\\\\.\\DISPLAY2");
        gd::routing::Config config;
        std::string error;
        check(gd::routing::parse_config(file.path.c_str(), config, error), "repeated key uses the last value");
        check(config.routes[0].monitor == L"\\\\.\\DISPLAY2", "last selector wins");
    }
    {
        File file{temporary_ini()};
        write_value(file.path, L"outputs", L"Enabled", L"1");
        write_value(file.path, L"outputs", L"MissingMonitor", L"disable");
        write_value(file.path, L"output.main", L"Enabled", L"1");
        write_value(file.path, L"output.main", L"Monitor", L"primary");
        write_value(file.path, L"output.main", L"X", L"-65536");
        write_value(file.path, L"output.main", L"Y", L"65536");
        gd::routing::Config config;
        std::string error;
        check(gd::routing::parse_config(file.path.c_str(), config, error), "documented offset range accepted");
        check(config.routes[0].x == -65536 && config.routes[0].y == 65536, "signed extrema kept");
        write_value(file.path, L"output.main", L"Width", L" 12 ");
        write_value(file.path, L"output.main", L"Height", L"12");
        check(gd::routing::parse_config(file.path.c_str(), config, error), "surrounding whitespace is trimmed");
        check(config.routes[0].width == 12, "trimmed width");
    }
    puts("PASS: strict output configuration parsing, defaults, environment precedence, empty/duplicate/overflow "
         "rejection and legacy-mode inertness");
}

// Routed per-side render policy: the Live2D draw gate and the compositing skip
// are derived from configuration only, per side, and never from the resolved
// monitor set.
void route_section(const std::wstring& path, const wchar_t* section, const wchar_t* enabled, const wchar_t* render) {
    write_value(path, section, L"Enabled", enabled);
    if (wcscmp(enabled, L"1") != 0)
        return;
    write_value(path, section, L"Monitor", L"primary");
    if (render)
        write_value(path, section, L"RenderLive2D", render);
}
void policy_test() {
    using gd::routing::Role;
    const Role sides[]{Role::Left, Role::Right};
    const auto expect = [](bool left_gate, bool right_gate, bool left_composite, bool right_composite,
                           const char* what) {
        check(gd::routing::requested(), "routed configuration is requested");
        check(gd::routing::suppress_live2d_draw(Role::Left) == left_gate, what);
        check(gd::routing::suppress_live2d_draw(Role::Right) == right_gate, what);
        check(gd::routing::suppress_side_compositing(Role::Left) == left_composite, what);
        check(gd::routing::suppress_side_compositing(Role::Right) == right_composite, what);
        check(gd::routing::characters_shown(Role::Left) == !left_gate, what);
        check(gd::routing::characters_shown(Role::Right) == !right_gate, what);
        for (Role role : {Role::Main, Role::Touch}) {
            check(!gd::routing::suppress_live2d_draw(role), "main and touch never gate Live2D");
            check(gd::routing::characters_shown(role), "main and touch always show their characters");
            check(!gd::routing::suppress_side_compositing(role), "main and touch compositing is never skipped");
        }
    };
    {
        // Legacy: no [outputs] section keeps every routed rule inert.
        File file{temporary_ini()};
        check(gd::routing::load(file.path.c_str()), "legacy configuration loads");
        check(!gd::routing::requested(), "legacy mode is not routed");
        for (Role role : {Role::Main, Role::Left, Role::Right, Role::Touch}) {
            check(!gd::routing::suppress_live2d_draw(role), "legacy mode gates no Live2D draw");
            check(!gd::routing::suppress_side_compositing(role), "legacy mode skips no compositing copy");
            check(gd::routing::characters_shown(role), "legacy mode shows every character");
        }
    }
    {
        // Fresh main-only default: both side routes off.
        File file{temporary_ini()};
        write_value(file.path, L"outputs", L"Enabled", L"1");
        write_value(file.path, L"output.main", L"Enabled", L"1");
        write_value(file.path, L"output.main", L"Monitor", L"primary");
        route_section(file.path, L"output.left", L"0", nullptr);
        route_section(file.path, L"output.right", L"0", nullptr);
        check(gd::routing::load(file.path.c_str()), "main-only configuration loads");
        expect(true, true, true, true, "configured-off sides gate their own Live2D draw and compositing");
        write_value(file.path, L"output.left", L"RenderLive2D", L"0");
        write_value(file.path, L"outputs", L"ForceResultLive2D", L"1");
        check(gd::routing::load(file.path.c_str()), "main-only results override loads");
        expect(false, true, true, true, "only the left character callback survives for results");
        check(!gd::routing::config().routes[unsigned(Role::Left)].enabled, "results never activate the output");
        {
            Env off(L"GDMOD_Outputs_ForceResultLive2D", L"0");
            check(gd::routing::load(file.path.c_str()), "results opt-out override loads");
            expect(true, true, true, true, "opt-out restores the original side gates");
        }
        write_value(file.path, L"outputs", L"ForceResultLive2D", L"2");
        check(!gd::routing::load(file.path.c_str()), "invalid results switch rejected");
    }
    {
        // Independent sides: the left route off must not gate the right draw.
        File file{temporary_ini()};
        write_value(file.path, L"outputs", L"Enabled", L"1");
        route_section(file.path, L"output.left", L"0", nullptr);
        route_section(file.path, L"output.right", L"1", L"1");
        check(gd::routing::load(file.path.c_str()), "left-off configuration loads");
        expect(true, false, true, false, "left-off keeps the right Live2D draw and compositing");
        write_value(file.path, L"outputs", L"ForceResultLive2D", L"1");
        check(gd::routing::load(file.path.c_str()), "results with right output loads");
        expect(false, false, true, false, "restoring results keeps right compositing and skips left copies");
    }
    {
        // RenderLive2D=0 while the route stays enabled gates only that draw.
        File file{temporary_ini()};
        write_value(file.path, L"outputs", L"Enabled", L"1");
        route_section(file.path, L"output.left", L"1", L"0");
        route_section(file.path, L"output.right", L"1", L"1");
        check(gd::routing::load(file.path.c_str()), "RenderLive2D=0 configuration loads");
        expect(true, false, false, false, "RenderLive2D=0 skips one side's draw but keeps its compositing");
        write_value(file.path, L"outputs", L"ForceResultLive2D", L"1");
        check(gd::routing::load(file.path.c_str()), "enabled left with saved results override loads");
        expect(true, false, false, false, "enabled left still respects its own RenderLive2D setting");
    }
    {
        File file{temporary_ini()};
        write_value(file.path, L"outputs", L"Enabled", L"1");
        route_section(file.path, L"output.left", L"1", L"1");
        route_section(file.path, L"output.right", L"1", L"0");
        check(gd::routing::load(file.path.c_str()), "right RenderLive2D=0 configuration loads");
        expect(false, true, false, false, "the right control is independent of the left control");
    }
    {
        File file{temporary_ini()};
        write_value(file.path, L"outputs", L"Enabled", L"1");
        route_section(file.path, L"output.left", L"1", L"1");
        route_section(file.path, L"output.right", L"1", nullptr);
        check(gd::routing::load(file.path.c_str()), "both sides enabled configuration loads");
        expect(false, false, false, false, "enabled sides keep their Live2D draw and compositing");
    }
    {
        // A missing monitor is a resolution problem, never a policy decision.
        File file{temporary_ini()};
        write_value(file.path, L"outputs", L"Enabled", L"1");
        write_value(file.path, L"outputs", L"MissingMonitor", L"primary");
        route_section(file.path, L"output.left", L"1", L"1");
        route_section(file.path, L"output.right", L"1", L"1");
        check(gd::routing::load(file.path.c_str()), "configured sides load with no monitor available");
        std::vector<gd::routing::MonitorInfo> none;
        gd::routing::Resolution resolution;
        gd::routing::resolve(gd::routing::config(), none, resolution);
        check(resolution.routed_count() == 0, "no destination is resolved without a monitor");
        expect(false, false, false, false, "a missing monitor keeps both configured sides render-ready");
    }
    {
        // Environment override reaches the new per-side key.
        File file{temporary_ini()};
        write_value(file.path, L"outputs", L"Enabled", L"1");
        route_section(file.path, L"output.left", L"1", L"1");
        route_section(file.path, L"output.right", L"1", L"1");
        Env gate(L"GDMOD_OutputLeft_RenderLive2D", L"0");
        check(gd::routing::load(file.path.c_str()), "environment override loads");
        expect(true, false, false, false, "GDMOD_OutputLeft_RenderLive2D=0 gates only the left draw");
    }
    // Restore legacy mode for any later check in this process.
    {
        File file{temporary_ini()};
        check(gd::routing::load(file.path.c_str()), "legacy configuration reloads");
        check(!gd::routing::requested(), "legacy mode restored");
        for (Role role : sides)
            check(!gd::routing::suppress_live2d_draw(role), "restored legacy mode gates nothing");
    }
    puts("PASS: routed per-side Live2D draw gate and compositing policy (main-only, per-side independence, "
         "RenderLive2D=0 while enabled, both on, missing monitor, environment override, legacy inertness)");
}

gd::routing::MonitorInfo make_monitor(const wchar_t* device, const wchar_t* target, int left, int top, int right,
                                      int bottom, bool primary = false) {
    gd::routing::MonitorInfo info;
    info.device = device;
    info.target = target;
    info.desktop = {left, top, right, bottom};
    info.primary = primary;
    return info;
}
gd::routing::Config single(const wchar_t* selector, int x, int y, unsigned width, unsigned height,
                           gd::routing::Role role = gd::routing::Role::Main) {
    gd::routing::Config config;
    config.enabled = true;
    auto& route = config.routes[size_t(role)];
    route.enabled = true;
    route.monitor = selector;
    route.x = x;
    route.y = y;
    route.width = width;
    route.height = height;
    return config;
}
void resolve_test() {
    {
        using namespace gd::routing;
        std::vector<MonitorInfo> inventory;
        for (unsigned i = 0; i < 4; ++i)
            inventory.push_back(make_monitor((L"\\\\.\\DISPLAY" + std::to_wstring(i + 1)).c_str(), L"", int(i) * 1920,
                                             0, int(i + 1) * 1920, 1080, i == 0));
        // Every subset, including main-off and all-off; assignments deliberately
        // reverse monitor order so role index cannot stand in for adapter index.
        for (unsigned mask = 0; mask < 16; ++mask) {
            gd::routing::Config config;
            config.enabled = true;
            unsigned expected = 0;
            for (unsigned role = 0; role < 4; ++role) {
                auto& route = config.routes[role];
                route.enabled = (mask & (1u << role)) != 0;
                route.monitor = inventory[3 - role].device;
                route.mode = OutputMode::Exclusive;
                route.refresh = 120;
                expected += route.enabled;
            }
            Resolution resolution;
            resolve(config, inventory, resolution);
            check(resolution.routed_count() == expected, "all exclusive output subsets supported");
            for (unsigned role = 0; role < 4; ++role)
                if (resolution.routed[role])
                    check(resolution.monitor[role].device == inventory[3 - role].device &&
                              resolution.placement[role].mode == OutputMode::Exclusive &&
                              resolution.placement[role].refresh == 120,
                          "exclusive assignment follows identity");
        }
        gd::routing::Config config;
        config.enabled = true;
        config.routes[0] = {true, L"primary"};
        config.routes[0].mode = OutputMode::Exclusive;
        config.routes[3] = {true, inventory[0].device};
        Resolution resolution;
        resolve(config, inventory, resolution);
        check(!resolution.routed[0] && !resolution.routed[3] && resolution.issues[0] == RouteIssue::ExclusiveConflict,
              "exclusive and borderless cannot share head");
        config.routes[3].monitor = L"\\\\.\\DISPLAY99";
        config.missing_monitor_primary = true;
        resolve(config, inventory, resolution);
        check(resolution.routed_count() == 0, "primary fallback cannot steal an exclusive head");
        config.missing_monitor_primary = false;
        resolve(config, inventory, resolution);
        check(resolution.routed_count() == 1 && resolution.routed[0], "missing route leaves valid exclusive head live");
        config.routes[3].monitor = inventory[1].device;
        inventory[1].desktop = inventory[0].desktop;
        resolve(config, inventory, resolution);
        check(resolution.routed_count() == 0, "clone surfaces cannot host independent exclusive routes");
    }
    using gd::routing::RouteIssue;
    check(gd::routing::role_count == 4, "four roles");
    const gd::routing::MonitorInfo primary =
        make_monitor(L"\\\\.\\DISPLAY1", L"\\\\?\\DISPLAY#AAA#1&0#{}", 0, 0, 1920, 1080, true);
    const gd::routing::MonitorInfo portrait =
        make_monitor(L"\\\\.\\DISPLAY2", L"\\\\?\\DISPLAY#BBB#2&0#{}", 1920, 0, 3000, 1920);
    const gd::routing::MonitorInfo negative =
        make_monitor(L"\\\\.\\DISPLAY3", L"\\\\?\\DISPLAY#CCC#3&0#{}", -1920, 200, 0, 1280);
    {
        std::vector<gd::routing::MonitorInfo> one{primary};
        gd::routing::Resolution resolution;
        gd::routing::resolve(single(L"primary", 0, 0, 0, 0), one, resolution);
        check(resolution.routed[0] && resolution.has_monitor[0] && resolution.monitor[0].device == L"\\\\.\\DISPLAY1",
              "primary resolves on a single-monitor setup");
        check(resolution.placement[0].destination.right == 1920 && resolution.placement[0].destination.bottom == 1080,
              "zero size pair uses the monitor extent");
    }
    {
        std::vector<gd::routing::MonitorInfo> many{primary, portrait, negative};
        gd::routing::Resolution resolution;
        gd::routing::resolve(single(L"\\\\.\\DISPLAY2", -300, 150, 800, 600), many, resolution);
        check(resolution.monitor[0].device == L"\\\\.\\DISPLAY2", "device name selects the monitor");
        const RECT& destination = resolution.placement[0].destination;
        check(destination.left == 1620 && destination.top == 150 && destination.right == 2420 &&
                  destination.bottom == 750,
              "destination is monitor-relative with signed offsets");
    }
    {
        std::vector<gd::routing::MonitorInfo> many{primary, portrait, negative};
        gd::routing::Resolution resolution;
        gd::routing::resolve(single(L"\\\\?\\display#ccc#3&0#{}", -100, -50, 640, 480), many, resolution);
        check(resolution.monitor[0].device == L"\\\\.\\DISPLAY3", "display interface path matches case-insensitively");
        check(resolution.placement[0].destination.left == -2020 && resolution.placement[0].destination.top == 150,
              "negative desktop origins are preserved");
    }
    {
        std::vector<gd::routing::MonitorInfo> forward{primary, portrait, negative};
        std::vector<gd::routing::MonitorInfo> reverse{negative, portrait, primary};
        gd::routing::Resolution first, second;
        gd::routing::resolve(single(L"\\\\.\\DISPLAY2", 0, 0, 0, 0), forward, first);
        gd::routing::resolve(single(L"\\\\.\\DISPLAY2", 0, 0, 0, 0), reverse, second);
        check(first.monitor[0].device == second.monitor[0].device, "device identity is stable across reordering");
        check(first.placement[0].destination.left == second.placement[0].destination.left, "same destination");
    }
    {
        std::vector<gd::routing::MonitorInfo> before{primary, portrait};
        std::vector<gd::routing::MonitorInfo> after{make_monitor(L"\\\\.\\DISPLAY1", L"", 1920, 0, 3000, 1920),
                                                    make_monitor(L"\\\\.\\DISPLAY2", L"", 0, 0, 1920, 1080, true)};
        gd::routing::Resolution first, second;
        gd::routing::resolve(single(L"\\\\.\\DISPLAY2", 0, 0, 0, 0), before, first);
        gd::routing::resolve(single(L"\\\\.\\DISPLAY2", 0, 0, 0, 0), after, second);
        check(first.placement[0].destination.left == 1920 && second.placement[0].destination.left == 0,
              "renumbered display follows its desktop rectangle");
    }
    {
        std::vector<gd::routing::MonitorInfo> many{primary, portrait};
        gd::routing::Config config = single(L"\\\\.\\DISPLAY9", 0, 0, 0, 0);
        gd::routing::Resolution resolution;
        gd::routing::resolve(config, many, resolution);
        check(!resolution.routed[0] && resolution.issues[0] == RouteIssue::MonitorMissing,
              "missing monitor disables the route by default");
        config.missing_monitor_primary = true;
        gd::routing::resolve(config, many, resolution);
        check(resolution.routed[0] && resolution.issues[0] == RouteIssue::PrimaryFallback &&
                  resolution.monitor[0].device == L"\\\\.\\DISPLAY1",
              "explicit primary fallback resolves");
    }
    {
        std::vector<gd::routing::MonitorInfo> many{primary, portrait};
        gd::routing::Config config;
        config.enabled = true;
        config.routes[0] = {true, L"\\\\.\\DISPLAY2", 0, 0, 1080, 1920, false};
        config.routes[1] = {true, L"\\\\.\\DISPLAY2", 0, 0, 1080, 960, false};
        config.routes[2] = {true, L"\\\\.\\DISPLAY2", 0, 960, 1080, 960, false};
        gd::routing::Resolution resolution;
        gd::routing::resolve(config, many, resolution);
        check(resolution.routed[0] && resolution.routed[1] && resolution.routed[2], "three routes on one monitor");
        check(resolution.placement[1].destination.bottom == 960 && resolution.placement[2].destination.top == 960 &&
                  resolution.placement[2].destination.bottom == 1920,
              "shared-monitor rectangles stay independent");
        check(resolution.issues[1] == RouteIssue::None, "no conflicts on one monitor");
    }
    {
        std::vector<gd::routing::MonitorInfo> many{primary, portrait};
        gd::routing::Config config;
        config.enabled = true;
        gd::routing::Resolution resolution;
        gd::routing::resolve(config, many, resolution);
        check(resolution.routed_count() == 0, "all-off is a valid configuration");
        config.routes[3] = {true, L"primary", 0, 0, 0, 0, false};
        gd::routing::resolve(config, many, resolution);
        check(resolution.routed_count() == 1 && resolution.routed[3] && !resolution.routed[0],
              "touch-only works with main off");
    }
    {
        std::vector<gd::routing::MonitorInfo> mirrors{make_monitor(L"\\\\.\\DISPLAY1", L"", 0, 0, 1920, 1080, true),
                                                      make_monitor(L"\\\\.\\DISPLAY2", L"", 0, 0, 1920, 1080)};
        gd::routing::Config config;
        config.enabled = true;
        config.routes[0] = {true, L"\\\\.\\DISPLAY1", 0, 0, 0, 0, false};
        config.routes[1] = {true, L"\\\\.\\DISPLAY2", 0, 0, 0, 0, false};
        gd::routing::Resolution resolution;
        gd::routing::resolve(config, mirrors, resolution);
        check(resolution.routed[0] && resolution.routed[1] && resolution.issues[1] == RouteIssue::CloneSharedDesktop,
              "cloned desktop surfaces are reported");
        bool reported = false;
        for (const auto& line : resolution.log)
            reported = reported || line.find("cloned") != std::string::npos;
        check(reported, "clone warning is logged");
    }
    {
        // A replacement monitor can keep the device name and rectangle while
        // the physical panel changes: the interface path is part of identity.
        std::vector<gd::routing::MonitorInfo> before{
            make_monitor(L"\\\\.\\DISPLAY1", L"\\\\?\\DISPLAY#AAA#1", 0, 0, 1920, 1080, true)};
        std::vector<gd::routing::MonitorInfo> after{
            make_monitor(L"\\\\.\\DISPLAY1", L"\\\\?\\DISPLAY#BBB#1", 0, 0, 1920, 1080, true)};
        check(gd::routing::inventory_signature(before) != gd::routing::inventory_signature(after),
              "target identity participates in the inventory signature");
        gd::routing::Config config = single(L"\\\\?\\DISPLAY#AAA#1", 0, 0, 0, 0);
        gd::routing::Resolution resolution;
        gd::routing::resolve(config, before, resolution);
        check(resolution.routed[0], "target route resolves before the replacement");
        gd::routing::resolve(config, after, resolution);
        check(!resolution.routed[0] && resolution.issues[0] == RouteIssue::MonitorMissing,
              "replaced monitor makes a target-selected route missing instead of leaving it on the wrong panel");
    }
    {
        std::vector<gd::routing::MonitorInfo> empty{make_monitor(L"\\\\.\\DISPLAY1", L"", 0, 0, 0, 0, true)};
        gd::routing::Resolution resolution;
        gd::routing::resolve(single(L"primary", 0, 0, 0, 0), empty, resolution);
        check(!resolution.routed[0] && resolution.issues[0] == RouteIssue::DestinationOverflow,
              "empty monitor extent is rejected");
        // A monitor whose desktop ends at the 32-bit limit: adding a signed
        // offset must be rejected in 64-bit arithmetic before any LONG cast.
        std::vector<gd::routing::MonitorInfo> edge{
            make_monitor(L"\\\\.\\DISPLAY1", L"", 2147483000, 0, 2147483647, 100, true)};
        gd::routing::Placement placement;
        RouteIssue issue = RouteIssue::None;
        check(!gd::routing::place_route(edge[0], {true, L"primary", 65536, 0, 64, 64, false}, placement, issue),
              "overflowing rectangle is rejected in 64-bit arithmetic");
        check(issue == RouteIssue::DestinationOverflow, "overflow issue recorded");
    }
    {
        for (unsigned count : {1u, 2u, 3u, 4u, 6u}) {
            std::vector<gd::routing::MonitorInfo> inventory;
            for (unsigned index = 0; index < count; ++index) {
                wchar_t device[32];
                swprintf_s(device, L"\\\\.\\DISPLAY%u", index + 1);
                inventory.push_back(make_monitor(device, L"", int(index) * 1920, (index % 2) ? 300 : 0,
                                                 int(index + 1) * 1920, (index % 2) ? 1380 : 1080, index == 0));
            }
            gd::routing::Config config;
            config.enabled = true;
            for (unsigned index = 0; index < gd::routing::role_count && index < count; ++index) {
                wchar_t selector[32];
                swprintf_s(selector, L"\\\\.\\DISPLAY%u", index + 1);
                config.routes[index] = {true, selector, 10, 20, 320, 240, false};
            }
            gd::routing::Resolution resolution;
            gd::routing::resolve(config, inventory, resolution);
            check(resolution.routed_count() == (count < 4 ? count : 4), "every available route resolves");
            for (unsigned index = 0; index < gd::routing::role_count; ++index) {
                if (!resolution.routed[index])
                    continue;
                const auto& destination = resolution.placement[index].destination;
                check(destination.left == int(index) * 1920 + 10 && destination.top == ((index % 2) ? 300 : 0) + 20 &&
                          destination.right - destination.left == 320 && destination.bottom - destination.top == 240,
                      "route rectangle follows its monitor");
            }
        }
    }
    {
        const RECT full = gd::routing::content_rect(1920, 1080, 3840, 2160, false);
        check(full.left == 0 && full.top == 0 && full.right == 1920 && full.bottom == 1080, "same aspect fills");
        const RECT letterbox = gd::routing::content_rect(1080, 1920, 3840, 2160, false);
        check(letterbox.left == 0 && letterbox.right == 1080 && letterbox.top == 656 && letterbox.bottom == 1264,
              "wide source letterboxes a portrait destination");
        const RECT pillar = gd::routing::content_rect(1000, 1000, 800, 1280, false);
        check(pillar.left == 187 && pillar.right == 812 && pillar.top == 0 && pillar.bottom == 1000,
              "portrait source pillarboxes a square destination");
        const RECT stretched = gd::routing::content_rect(1000, 1000, 800, 1280, true);
        check(stretched.left == 0 && stretched.right == 1000 && stretched.bottom == 1000, "stretch fills");
        const RECT scaled = gd::routing::content_rect(1920, 1080, 800, 1280, false);
        check(scaled.left == 622 && scaled.right == 1297 && scaled.bottom == 1080, "portrait source fit to landscape");
        POINT native{};
        check(gd::routing::map_pointer(letterbox, 800, 1280, POINT{0, 656}, native) && native.x == 0 && native.y == 0,
              "top-left content corner maps to the native origin");
        // A 608-line letterbox cannot cover 1280 native lines: the last visible
        // row maps to floor(607 * 1280 / 608) == 1277, not 1279.
        check(gd::routing::map_pointer(letterbox, 800, 1280, POINT{1079, 1263}, native) && native.x == 799 &&
                  native.y == 1277,
              "bottom visible content row maps to the exact floor of the native extent");
        check(!gd::routing::map_pointer(letterbox, 800, 1280, POINT{500, 655}, native), "top bar is rejected");
        check(!gd::routing::map_pointer(letterbox, 800, 1280, POINT{500, 1264}, native), "bottom bar is rejected");
        check(!gd::routing::map_pointer(pillar, 800, 1280, POINT{186, 500}, native), "left bar is rejected");
        check(!gd::routing::map_pointer(pillar, 800, 1280, POINT{812, 500}, native), "right bar is rejected");
    }
    puts("PASS: monitor resolution (1/2/3/4/6 synthetic inventories), stable identities, negative origins, "
         "shared-monitor rectangles, missing monitors, all-off/touch-only, clones, 64-bit placement and "
         "contain/stretch geometry");
}

// ---- input -------------------------------------------------------------
struct Recording {
    unsigned count = 0;
    UINT message = 0;
    WPARAM wparam = 0;
    HWND window = nullptr;
    POINT client{0, 0};
    unsigned client_width = 0, client_height = 0;
};
Recording recording;
bool promotion_detector_result = false;
bool promotion_detector() {
    return promotion_detector_result;
}
LRESULT WINAPI recording_handler(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    recording.count++;
    recording.message = message;
    recording.wparam = wparam;
    recording.window = window;
    recording.client = POINT{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
    RECT client{};
    GetClientRect(window, &client);
    recording.client_width = unsigned(client.right - client.left);
    recording.client_height = unsigned(client.bottom - client.top);
    return 0;
}
void input_test() {
    using gd::routing::InputEvent;
    const RECT content{100, 50, 700, 850};
    gd::routing::TouchTracker tracker;
    tracker.configure(content, 800, 1280);
    {
        const auto down = tracker.mouse(true, false, false, POINT{100, 50});
        check(down.event == InputEvent::Down && down.native.x == 0 && down.native.y == 0,
              "press on the top-left content corner");
        const auto move = tracker.mouse(false, false, true, POINT{699, 849});
        check(move.event == InputEvent::Move && move.native.x == 798 && move.native.y == 1278,
              "drag to the bottom-right content corner");
        check(tracker.mouse(false, true, false, POINT{699, 849}).event == InputEvent::Up, "release inside content");
        check(!tracker.pressed(), "release clears the contact");
    }
    {
        check(tracker.mouse(true, false, false, POINT{99, 50}).event == InputEvent::None, "left bar press ignored");
        check(tracker.mouse(true, false, false, POINT{500, 49}).event == InputEvent::None, "top bar press ignored");
        check(!tracker.pressed(), "bar press does not start a contact");
    }
    {
        check(tracker.mouse(true, false, false, POINT{400, 400}).event == InputEvent::Down, "press inside content");
        const auto outside = tracker.mouse(false, false, true, POINT{-500, 4000});
        check(outside.event == InputEvent::Move && outside.native.x == 0 && outside.native.y == 1278,
              "drag outside content clamps to the edge");
        const auto up = tracker.mouse(false, true, false, POINT{-500, 4000});
        check(up.event == InputEvent::Up && up.native.y == 1278, "release outside still releases the contact");
        check(!tracker.pressed(), "release outside clears the contact");
    }
    {
        check(tracker.mouse(true, false, false, POINT{300, 300}).event == InputEvent::Down, "press for cancel");
        const auto cancel = tracker.cancel();
        check(cancel.event == InputEvent::Up && cancel.native.x == 266, "focus loss releases the active contact");
        check(tracker.cancel().event == InputEvent::None, "second cancel is a no-op");
    }
    {
        check(tracker.touch_down(7, POINT{200, 200}).event == InputEvent::Down, "first touch starts a contact");
        check(tracker.touch_down(8, POINT{300, 300}).event == InputEvent::None, "second contact is ignored");
        check(tracker.touch_move(8, POINT{400, 400}).event == InputEvent::None, "second contact cannot move the first");
        const auto move = tracker.touch_move(7, POINT{500, 500});
        check(move.event == InputEvent::Move && move.native.x == 533, "tracked contact moves");
        check(tracker.touch_up(8, POINT{0, 0}).event == InputEvent::None, "second contact cannot release the first");
        check(tracker.touch_up(7, POINT{500, 500}).event == InputEvent::Up, "tracked contact releases");
        check(!tracker.pressed(), "touch release clears the contact");
    }
    {
        // A real mouse press during a touch contact is ignored, and the
        // contact keeps working; promotion is filtered per message in the
        // window procedure, never by sticky state.
        check(tracker.touch_down(3, POINT{200, 200}).event == InputEvent::Down, "touch down");
        check(tracker.mouse(true, false, false, POINT{200, 200}).event == InputEvent::None, "mouse down ignored");
        check(tracker.touch_up(3, POINT{200, 200}).event == InputEvent::Up, "touch up");
        check(tracker.mouse(true, false, false, POINT{200, 200}).event == InputEvent::Down,
              "the next physical mouse press is accepted");
        tracker.cancel();
    }

    // Production window path: real window, real messages, the fixed-extent
    // input bridge, and the substituted native handler.
    gd::routing::set_native_input_handler(recording_handler);
    gd::routing::set_promotion_detector(promotion_detector);
    check(gd::routing::register_output_windows(), "output window class registers");
    HWND window =
        CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"GdArenaFixOutput", L"routing input test",
                        WS_POPUP | WS_VISIBLE, 0, 0, 1000, 1000, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    check(window != nullptr, "destination window created");
    gd::routing::WindowTarget target;
    target.role = gd::routing::Role::Touch;
    target.selection = true;
    target.content = content;
    gd::routing::attach_window(window, target);
    check(gd::routing::owns_window(window), "window is attached");
    recording = {};
    PostMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(10, 10));
    gd::routing::pump_window_messages();
    check(recording.count == 0, "bar press never reaches the native handler");
    PostMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(500, 500));
    gd::routing::pump_window_messages();
    check(recording.count == 1 && recording.message == WM_LBUTTONDOWN, "content press reaches the native handler");
    check(recording.window == gd::routing::input_bridge_window(), "native handler is driven through the input bridge");
    check(recording.client_width == 800 && recording.client_height == 1280, "bridge client is the native extent");
    check(recording.client.x == 533 && recording.client.y == 720, "logical point arrives without rounding loss");
    PostMessageW(window, WM_KILLFOCUS, 0, 0);
    gd::routing::pump_window_messages();
    check(recording.count == 2 && recording.message == WM_LBUTTONUP, "focus loss releases the injected contact");
    PostMessageW(window, WM_TOUCH, 0, 0);
    gd::routing::pump_window_messages();
    check(recording.count == 2, "rejected touch message is closed without injecting input");

    // Promotion filter: a promoted mouse message is dropped, the following
    // real mouse message is delivered.
    promotion_detector_result = true;
    PostMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(300, 300));
    gd::routing::pump_window_messages();
    check(recording.count == 2, "promoted mouse down is dropped");
    promotion_detector_result = false;
    PostMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(300, 300));
    gd::routing::pump_window_messages();
    check(recording.count == 3 && recording.message == WM_LBUTTONDOWN, "real mouse down is delivered");
    PostMessageW(window, WM_LBUTTONUP, 0, MAKELPARAM(300, 300));
    gd::routing::pump_window_messages();
    check(recording.count == 4 && recording.message == WM_LBUTTONUP, "release after the touch ends");
    gd::routing::detach_window(window);
    DestroyWindow(window);

    // Exact inverse through the bridge for a client narrower than the native
    // extent: content 450 wide at x=8 in a 640 pixel client. The old full-client
    // inverse lost this case (14 -> 12 -> 15).
    HWND narrow = CreateWindowExW(WS_EX_NOACTIVATE, L"GdArenaFixOutput", L"routing narrow output", WS_POPUP, 0, 0, 640,
                                  800, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    check(narrow != nullptr, "narrow destination window");
    gd::routing::WindowTarget narrow_target;
    narrow_target.role = gd::routing::Role::Touch;
    narrow_target.selection = true;
    narrow_target.content = RECT{8, 0, 458, 800};
    gd::routing::attach_window(narrow, narrow_target);
    recording = {};
    PostMessageW(narrow, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(14, 400));
    gd::routing::pump_window_messages();
    check(recording.count == 1 && recording.client.x == 10, "narrow client maps to the exact logical column");
    check(recording.client_width == 800, "bridge keeps the native width regardless of the visible client");
    gd::routing::detach_window(narrow);
    DestroyWindow(narrow);

    {
        // Promotion is per message and touch-only: the signature alone marks a
        // pen, the touch bit must be set.
        check(!gd::routing::promoted_touch_extra(0), "no extra info is not promotion");
        check(!gd::routing::promoted_touch_extra(0x0FF515700), "pen promotion is not treated as touch");
        check(gd::routing::promoted_touch_extra(0x0FF515780), "touch promotion is recognised");
        check(gd::routing::promoted_touch_extra(static_cast<LPARAM>(0x0FF5157A3)),
              "touch promotion keeps its cursor id");
        check(!gd::routing::promoted_touch_extra(0x0FF515700), "signature without the touch bit is a pen");
    }
    {
        // Native handler gate: only the bridge carries selection input, while
        // keyboard/lifecycle messages stay available to the game windows.
        gd::routing::ensure_input_bridge();
        HWND bridge = gd::routing::input_bridge_window();
        check(bridge != nullptr, "input bridge exists");
        HWND native = CreateWindowExW(0, L"STATIC", L"native-like source window", WS_POPUP, 0, 0, 32, 32, nullptr,
                                      nullptr, GetModuleHandleW(nullptr), nullptr);
        check(native != nullptr, "native-like window");
        check(gd::routing::native_input_allowed(bridge, WM_LBUTTONDOWN), "bridge may drive selection");
        check(gd::routing::native_input_allowed(bridge, WM_TOUCH), "bridge may drive touch selection");
        check(!gd::routing::native_input_allowed(native, WM_LBUTTONDOWN),
              "source windows cannot drive selection with the mouse");
        check(!gd::routing::native_input_allowed(native, WM_TOUCH), "source windows cannot drive selection with touch");
        check(gd::routing::native_input_allowed(native, WM_KEYDOWN), "keyboard still reaches the game window");
        check(gd::routing::native_input_allowed(native, WM_CLOSE), "close still reaches the game window");
        check(gd::routing::native_input_allowed(native, WM_ACTIVATE), "activation still reaches the game window");
        check(gd::routing::selection_message(WM_LBUTTONDBLCLK), "double click is a selection message");
        check(!gd::routing::native_input_allowed(native, WM_LBUTTONDBLCLK),
              "source windows cannot drive selection with a double click");
        check(gd::routing::native_input_allowed(bridge, WM_LBUTTONDBLCLK), "bridge may drive a double click");
        check(!gd::routing::native_input_allowed(nullptr, WM_LBUTTONDOWN), "no window means no selection");
        DestroyWindow(native);
    }

    {
        // The routed touch output never takes focus; losing focus on another
        // owned window must still release the held touch contact, exactly once.
        HWND main_like = CreateWindowExW(WS_EX_NOACTIVATE, L"GdArenaFixOutput", L"routing focus output", WS_POPUP, 0, 0,
                                         640, 480, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        HWND touch_like = CreateWindowExW(WS_EX_NOACTIVATE, L"GdArenaFixOutput", L"routing touch output", WS_POPUP, 0,
                                          0, 800, 1280, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        check(main_like && touch_like, "focus fixture windows");
        gd::routing::WindowTarget main_target;
        main_target.role = gd::routing::Role::Main;
        main_target.selection = false;
        main_target.content = RECT{0, 0, 640, 480};
        gd::routing::attach_window(main_like, main_target);
        gd::routing::WindowTarget touch_target;
        touch_target.role = gd::routing::Role::Touch;
        touch_target.selection = true;
        touch_target.content = RECT{0, 0, 800, 1280};
        gd::routing::attach_window(touch_like, touch_target);
        recording = {};
        PostMessageW(touch_like, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(400, 640));
        gd::routing::pump_window_messages();
        check(recording.count == 1 && recording.message == WM_LBUTTONDOWN, "touch contact starts");
        PostMessageW(main_like, WM_ACTIVATE, WA_INACTIVE, 0);
        gd::routing::pump_window_messages();
        check(recording.count == 2 && recording.message == WM_LBUTTONUP,
              "focus loss on another owned window releases the touch contact");
        PostMessageW(main_like, WM_ACTIVATE, WA_INACTIVE, 0);
        gd::routing::pump_window_messages();
        check(recording.count == 2, "a second focus loss does not release twice");
        gd::routing::detach_window(main_like);
        gd::routing::detach_window(touch_like);
        DestroyWindow(main_like);
        DestroyWindow(touch_like);
    }

    // Windows that are not the routed touch output never inject input.
    HWND other = CreateWindowExW(WS_EX_NOACTIVATE, L"GdArenaFixOutput", L"routing passive output", WS_POPUP, 0, 0, 320,
                                 240, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    check(other != nullptr, "passive destination window");
    gd::routing::WindowTarget passive;
    passive.role = gd::routing::Role::Main;
    passive.selection = false;
    passive.content = RECT{0, 0, 320, 240};
    gd::routing::attach_window(other, passive);
    recording = {};
    PostMessageW(other, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(160, 120));
    gd::routing::pump_window_messages();
    check(recording.count == 0, "non-touch routed windows do not generate selection input");
    gd::routing::detach_window(other);
    DestroyWindow(other);
    {
        HWND native = CreateWindowExA(0, "STATIC", "SMALL", WS_POPUP, 0, 0, 1000, 1000, nullptr, nullptr,
                                      GetModuleHandleW(nullptr), nullptr);
        check(native && gd::routing::attach_native_window(native, target), "borrow ANSI game window");
        recording = {};
        SendMessageW(native, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(500, 500));
        check(recording.count == 1 && recording.client.x == 533 && recording.client.y == 720,
              "borrowed touch HWND maps once through bridge");
        PostMessageW(native, WM_KEYDOWN, VK_F12, 0);
        gd::routing::pump_window_messages();
        MSG key{};
        check(PeekMessageW(&key, native, WM_KEYDOWN, WM_KEYDOWN, PM_REMOVE) && key.wParam == VK_F12,
              "game retains keyboard queue");
        check(gd::routing::detach_native_window(native) && IsWindow(native) && !gd::routing::owns_window(native),
              "detach keeps game HWND alive");
        check(recording.count == 2 && recording.message == WM_LBUTTONUP, "detach cancels native contact");
        check(gd::routing::attach_native_window(native, target), "reborrow after release");
        DestroyWindow(native);
        check(!gd::routing::owns_window(native), "native destruction invalidates attachment");
    }
    {
        // A pending quit must be left for the game's loop: the pump returns and
        // the WM_QUIT stays queued (no absorb, no spin).
        PostQuitMessage(7);
        gd::routing::pump_window_messages();
        MSG message{};
        check(PeekMessageW(&message, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE) != FALSE, "quit stays queued");
        check(message.wParam == 7, "quit value preserved");
    }
    gd::routing::set_promotion_detector(nullptr);
    gd::routing::set_native_input_handler(nullptr);
    puts("PASS: routed input corners, bars, drag/release outside, cancel, multi-contact, touch-only per-message "
         "promotion, native selection gate and exact bridge mapping through the production window path");
}

// ---- D3D fixture -------------------------------------------------------
struct Source {
    gd::routing::Role role;
    unsigned width = 0, height = 0;
    D3DCOLOR color = 0;
    IDirect3DSurface9* surface = nullptr;
    IDirect3DSwapChain9* chain = nullptr;
};
uint32_t read_pixel(IDirect3DDevice9Ex* device, IDirect3DSurface9* surface, unsigned x, unsigned y) {
    D3DSURFACE_DESC desc{};
    check(SUCCEEDED(surface->GetDesc(&desc)), "surface description");
    IDirect3DSurface9* readable = nullptr;
    check(SUCCEEDED(device->CreateOffscreenPlainSurface(desc.Width, desc.Height, desc.Format, D3DPOOL_SYSTEMMEM,
                                                        &readable, nullptr)),
          "create readback surface");
    check(SUCCEEDED(device->GetRenderTargetData(surface, readable)), "read destination back buffer");
    D3DLOCKED_RECT lock{};
    check(SUCCEEDED(readable->LockRect(&lock, nullptr, D3DLOCK_READONLY)), "lock readback");
    const auto* row = static_cast<const uint8_t*>(lock.pBits) + size_t(y) * lock.Pitch;
    const uint32_t value = *reinterpret_cast<const uint32_t*>(row + size_t(x) * 4) & 0xffffff;
    readable->UnlockRect();
    readable->Release();
    return value;
}
void fill_source(IDirect3DDevice9Ex* device, Source& source, IDirect3DSurface9* previous) {
    check(SUCCEEDED(device->SetRenderTarget(0, source.surface)), "bind source");
    check(SUCCEEDED(device->Clear(0, nullptr, D3DCLEAR_TARGET, source.color, 1.0f, 0)), "clear source");
    check(SUCCEEDED(device->SetRenderTarget(0, previous)), "restore render target");
}
// Opt-in: changes real display ownership briefly. Not part of unattended CTest.
void exclusive_d3d_test() {
    using namespace gd::routing;
    using namespace gd::routing::detail;
    using Microsoft::WRL::ComPtr;
    const auto inventory = enumerate_monitors();
    check(!inventory.empty(), "exclusive test requires an attached monitor");
    const ScopedDpiAwareness dpi;
    HWND host = CreateWindowExW(0, L"STATIC", L"exclusive source", WS_POPUP, 0, 0, 64, 64, nullptr, nullptr,
                                GetModuleHandleW(nullptr), nullptr);
    check(host != nullptr, "exclusive source window");
    struct Cleanup {
        HWND window;
        ~Cleanup() {
            gd::routing::detail::release();
            DestroyWindow(window);
        }
    } cleanup{host};
    ComPtr<IDirect3D9Ex> factory;
    check(SUCCEEDED(Direct3DCreate9Ex(D3D_SDK_VERSION, &factory)), "exclusive fixture factory");
    D3DPRESENT_PARAMETERS pp{};
    pp.Windowed = TRUE;
    pp.hDeviceWindow = host;
    pp.BackBufferWidth = pp.BackBufferHeight = 64;
    pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    pp.BackBufferCount = 1;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    ComPtr<IDirect3DDevice9Ex> source_device;
    check(SUCCEEDED(factory->CreateDeviceEx(0, D3DDEVTYPE_HAL, host,
                                            D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_MULTITHREADED, &pp, nullptr,
                                            &source_device)),
          "exclusive fixture source device");
    // Production's factory hook recognizes 3840x2160 game devices. Exclusive
    // destinations must bypass it even when their fullscreen mode is also 4K.
    gd::wrap_factory(factory.Get());
    std::array<ComPtr<IDirect3DSurface9>, 4> owned_sources;
    std::array<IDirect3DSurface9*, 4> sources{};
    const DWORD colors[]{0xffcc3311, 0xff22bb44, 0xff3366dd, 0xffddbb33};
    for (unsigned i = 0; i < 4; ++i) {
        check(SUCCEEDED(source_device->CreateRenderTarget(64, 64, D3DFMT_X8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE,
                                                          &owned_sources[i], nullptr)),
              "exclusive fixture role surface");
        sources[i] = owned_sources[i].Get();
    }
    std::string error;
    const unsigned count = unsigned((std::min)(inventory.size(), size_t(4)));
    for (unsigned enabled = 1; enabled <= count; ++enabled) {
        for (unsigned rotation = 0; rotation < 4; ++rotation) {
            gd::routing::Config config;
            config.enabled = true;
            for (unsigned i = 0; i < enabled; ++i) {
                auto& route = config.routes[(i + rotation) % 4];
                route.enabled = true;
                route.mode = OutputMode::Exclusive;
                route.monitor = inventory[count - 1 - i].device;
                route.stretch = true;
            }
            Resolution resolution;
            resolve(config, inventory, resolution);
            SourceWindows native{};
            const auto primary = cadence_role(resolution);
            native[size_t(primary)] = host;
            const auto style = GetWindowLongPtrW(host, GWL_STYLE);
            const auto ex = GetWindowLongPtrW(host, GWL_EXSTYLE);
            RECT before{};
            GetWindowRect(host, &before);
            check(prepare(source_device.Get(), resolution, error, native), error.c_str());
            const HWND focus = destination_window(cadence_role(resolution));
            check(focus == host && IsWindowVisible(host), "exclusive cadence reuses the game's device HWND");
            SetForegroundWindow(focus);
            pump_window_messages();
            // Verify that the source device can still render AFTER exclusive
            // ownership is acquired, not merely copy a pre-existing allocation.
            for (unsigned i = 0; i < 4; ++i)
                check(SUCCEEDED(source_device->ColorFill(sources[i], nullptr, colors[i])), "source remains renderable");
            auto frame = copy(sources, resolution);
            check(frame.copied == enabled && frame.failed == 0, "every exclusive role copies");
            for (unsigned i = 0; i < 4; ++i) {
                auto* chain = destination_chain(Role(i));
                if (!resolution.routed[i]) {
                    check(chain == nullptr && destination_window(Role(i)) == nullptr, "disabled role claims nothing");
                    continue;
                }
                check(chain != nullptr, "exclusive route has a swapchain");
                D3DPRESENT_PARAMETERS actual{};
                check(SUCCEEDED(chain->GetPresentParameters(&actual)) && !actual.Windowed &&
                          actual.hDeviceWindow == destination_window(Role(i)),
                      "actual exclusive swapchain, not borderless fallback");
                ComPtr<IDirect3DDevice9> owner;
                ComPtr<IDirect3DDevice9Ex> owner_ex;
                ComPtr<IDirect3DSurface9> back;
                chain->GetDevice(&owner);
                owner.As(&owner_ex);
                chain->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &back);
                check(read_pixel(owner_ex.Get(), back.Get(), actual.BackBufferWidth / 2, actual.BackBufferHeight / 2) ==
                          (colors[i] & 0xffffff),
                      "exclusive output contains its assigned role pixels");
            }
            frame = present_copies();
            check(frame.presented == enabled && !frame.failed, "all enabled exclusive outputs display");
            // A second frame exercises the consumer fence before overwrite.
            frame = present(sources, resolution);
            check(frame.presented == enabled && !frame.failed, "exclusive frame reuse is synchronized");
            release();
            RECT after{};
            check(GetWindowRect(host, &after) && EqualRect(&before, &after) && !owns_window(host) &&
                      GetWindowLongPtrW(host, GWL_STYLE) == style && GetWindowLongPtrW(host, GWL_EXSTYLE) == ex,
                  "exclusive teardown restores original window");
        }
    }
    {
        Resolution failure;
        failure.routed[0] = failure.routed[3] = true;
        failure.monitor[0] = failure.monitor[3] = inventory.front();
        failure.monitor[0].device = L"\\\\.\\DISPLAY999";
        for (unsigned role : {0u, 3u}) {
            failure.placement[role].mode = OutputMode::Exclusive;
            failure.placement[role].destination = inventory.front().desktop;
            failure.placement[role].stretch = true;
        }
        check(prepare(source_device.Get(), failure, error, {host}), "unavailable native adapter is isolated");
        check(IsWindow(host) && !owns_window(host), "both failed attempts return the native HWND intact");
        check(!destination_chain(Role::Main) && destination_chain(Role::Touch),
              "failed main leaves touch fullscreen available");
        ComPtr<IDirect3DDevice9> owner;
        destination_chain(Role::Touch)->GetDevice(&owner);
        D3DDEVICE_CREATION_PARAMETERS creation{};
        owner->GetCreationParameters(&creation);
        check(creation.hFocusWindow == destination_window(Role::Touch), "surviving touch becomes common focus");
        SetForegroundWindow(destination_window(Role::Touch));
        auto frame = present(sources, failure);
        check(frame.presented == 1 && frame.cadence, "surviving touch becomes cadence after main failure");
        owner.Reset();
        release();
    }
    {
        Resolution invalid;
        invalid.routed[0] = true;
        invalid.monitor[0] = inventory.front();
        auto& placement = invalid.placement[0];
        placement.mode = OutputMode::Exclusive;
        placement.destination = inventory.front().desktop;
        placement.refresh = 999;
        check(prepare(source_device.Get(), invalid, error, {host}), "retry unsupported custom mode");
        auto chain = destination_chain(Role::Main);
        D3DPRESENT_PARAMETERS actual{};
        check(chain && SUCCEEDED(chain->GetPresentParameters(&actual)) && actual.hDeviceWindow == host &&
                  !actual.Windowed && actual.FullScreen_RefreshRateInHz != 999,
              "desktop recovery retains exclusive fullscreen on the native HWND");
        SetForegroundWindow(host);
        check(present(sources, invalid).cadence, "recovered exclusive output displays");
        release();
    }
    // Exercise the cross-adapter fallback on one GPU by disabling sharing in
    // the fixture. This proves pixel transfer, not physical cross-GPU ownership.
    const auto& monitor = inventory.front();
    HWND output = CreateWindowExW(0, L"STATIC", L"exclusive CPU transfer", WS_POPUP | WS_VISIBLE, monitor.desktop.left,
                                  monitor.desktop.top, monitor.desktop.right - monitor.desktop.left,
                                  monitor.desktop.bottom - monitor.desktop.top, nullptr, nullptr,
                                  GetModuleHandleW(nullptr), nullptr);
    Cleanup output_cleanup{output};
    {
        ExclusiveOutput destination;
        const unsigned width = unsigned(monitor.desktop.right - monitor.desktop.left);
        const unsigned height = unsigned(monitor.desktop.bottom - monitor.desktop.top);
        check(destination.create(source_device.Get(), output, output, monitor, width, height, 0, true, error, false),
              error.c_str());
        SetForegroundWindow(output);
        check(!destination.shared(), "CPU transfer fixture does not share allocations");
        check(destination.copy(source_device.Get(), sources[3], RECT{0, 0, LONG(width), LONG(height)}) == S_OK,
              "CPU transfer copies role pixels");
        ComPtr<IDirect3DSurface9> back;
        ComPtr<IDirect3DDevice9> owner;
        ComPtr<IDirect3DDevice9Ex> owner_ex;
        destination.chain()->GetDevice(&owner);
        owner.As(&owner_ex);
        destination.chain()->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &back);
        check(read_pixel(owner_ex.Get(), back.Get(), width / 2, height / 2) == (colors[3] & 0xffffff),
              "CPU readback/upload reaches the fullscreen backbuffer");
        check(destination.present() == S_OK, "CPU transfer presents exclusive");
    }
    {
        ExclusiveOutput unsupported;
        check(!unsupported.create(source_device.Get(), output, output, monitor, 13, 17, 999, true, error),
              "unsupported fullscreen mode fails without a borderless fallback");
    }
    Resolution none;
    check(prepare(source_device.Get(), none, error), "all-off exclusive layout prepares");
    check(present(sources, none).presented == 0, "all-off layout claims no screen");
    release();
    check(SUCCEEDED(source_device->ResetEx(&pp, nullptr)), "source resets after exclusive resources release");
    const auto restored = enumerate_monitors();
    check(inventory_signature(restored) == inventory_signature(inventory), "desktop geometry restored after release");
    printf("PASS: exclusive D3D9Ex, 1..%u physical outputs, each role as cadence, disabled roles, GPU and CPU "
           "pixel transfer, frame reuse, invalid mode, all-off, source reset and desktop restoration\n",
           count);
}
void d3d_test() {
    using gd::routing::Role;
    using gd::routing::detail::destination_chain;
    using gd::routing::detail::destination_window;
    const auto monitors = gd::routing::enumerate_monitors();
    if (monitors.empty()) {
        puts("SKIP: no display adapter is available for the routed D3D fixture");
        return;
    }
    const auto monitor = monitors.front();
    IDirect3D9Ex* factory = nullptr;
    check(SUCCEEDED(Direct3DCreate9Ex(D3D_SDK_VERSION, &factory)), "Direct3DCreate9Ex");
    HWND host = CreateWindowExW(0, L"STATIC", L"routing d3d host", WS_POPUP, 0, 0, 64, 64, nullptr, nullptr,
                                GetModuleHandleW(nullptr), nullptr);
    check(host != nullptr, "host window");
    D3DPRESENT_PARAMETERS pp{};
    pp.BackBufferWidth = 64;
    pp.BackBufferHeight = 64;
    pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    pp.BackBufferCount = 1;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.Windowed = TRUE;
    pp.hDeviceWindow = host;
    IDirect3DDevice9Ex* device = nullptr;
    check(SUCCEEDED(factory->CreateDeviceEx(0, D3DDEVTYPE_HAL, host, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, nullptr,
                                            &device)),
          "create fixture device");
    IDirect3DSurface9* previous = nullptr;
    device->GetRenderTarget(0, &previous);

    // Two shapes of source: plain render targets (what Spice's fake chains
    // expose) and a real additional-swapchain back buffer.
    Source sources[4] = {{Role::Main, 160, 90, D3DCOLOR_XRGB(255, 0, 0), nullptr, nullptr},
                         {Role::Left, 54, 96, D3DCOLOR_XRGB(0, 255, 0), nullptr, nullptr},
                         {Role::Right, 54, 96, D3DCOLOR_XRGB(0, 0, 255), nullptr, nullptr},
                         {Role::Touch, 40, 64, D3DCOLOR_XRGB(255, 255, 0), nullptr, nullptr}};
    for (unsigned index = 0; index < 3; ++index)
        check(SUCCEEDED(device->CreateRenderTarget(sources[index].width, sources[index].height, D3DFMT_X8R8G8B8,
                                                   D3DMULTISAMPLE_NONE, 0, FALSE, &sources[index].surface, nullptr)),
              "create fake-chain-shaped source");
    D3DPRESENT_PARAMETERS extra{};
    extra.BackBufferWidth = sources[3].width;
    extra.BackBufferHeight = sources[3].height;
    extra.BackBufferFormat = D3DFMT_X8R8G8B8;
    extra.BackBufferCount = 1;
    extra.SwapEffect = D3DSWAPEFFECT_DISCARD;
    extra.Windowed = TRUE;
    extra.hDeviceWindow = host;
    check(SUCCEEDED(device->CreateAdditionalSwapChain(&extra, &sources[3].chain)), "create real source chain");
    check(SUCCEEDED(sources[3].chain->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &sources[3].surface)),
          "source chain back buffer");
    for (auto& source : sources)
        fill_source(device, source, previous);
    device->SetRenderTarget(0, previous);
    if (previous)
        previous->Release();

    gd::routing::Resolution resolution;
    resolution.routed = {true, true, true, true};
    resolution.placement[0].destination = {monitor.desktop.left + 20, monitor.desktop.top + 20,
                                           monitor.desktop.left + 340, monitor.desktop.top + 340};
    resolution.placement[1].destination = {monitor.desktop.left + 350, monitor.desktop.top + 20,
                                           monitor.desktop.left + 530, monitor.desktop.top + 340};
    resolution.placement[2].destination = {monitor.desktop.left + 540, monitor.desktop.top + 20,
                                           monitor.desktop.left + 720, monitor.desktop.top + 340};
    resolution.placement[3].destination = {monitor.desktop.left + 730, monitor.desktop.top + 20,
                                           monitor.desktop.left + 890, monitor.desktop.top + 276};
    std::string error;
    check(gd::routing::detail::prepare(device, resolution, error, {host, host}), "prepare destinations");
    check(destination_window(Role::Main) == host && destination_window(Role::Left) != host,
          "borrow a shared native window only once");
    check(gd::routing::detail::prepared(), "destinations are prepared");
    for (unsigned index = 0; index < 4; ++index) {
        check(destination_chain(sources[index].role) != nullptr && destination_window(sources[index].role) != nullptr,
              "each route owns a destination window and chain");
        const RECT& expected = resolution.placement[index].destination;
        const gd::routing::ScopedDpiAwareness dpi;
        RECT client{};
        check(GetClientRect(destination_window(sources[index].role), &client) != FALSE, "destination client rect");
        check(client.right - client.left == expected.right - expected.left &&
                  client.bottom - client.top == expected.bottom - expected.top,
              "destination client equals the requested physical size");
    }

    std::array<IDirect3DSurface9*, gd::routing::role_count> bindings{};
    for (unsigned index = 0; index < 4; ++index)
        bindings[index] = sources[index].surface;
    const auto copied = gd::routing::detail::copy(bindings, resolution);
    check(copied.copied == 4 && copied.failed == 0, "every route is copied once");
    check(gd::routing::detail::cadence_role(resolution) == Role::Main, "main is the cadence route");
    // Read the destination back buffer between copy and present. All four roles
    // are distinguishable, including touch.
    for (unsigned index = 0; index < 4; ++index) {
        IDirect3DSurface9* target = nullptr;
        check(SUCCEEDED(destination_chain(sources[index].role)->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &target)),
              "destination back buffer");
        D3DSURFACE_DESC desc{};
        target->GetDesc(&desc);
        const uint32_t middle = read_pixel(device, target, desc.Width / 2, desc.Height / 2);
        check(middle == (sources[index].color & 0xffffff), "destination shows the right role colour");
        target->Release();
    }
    {
        // Main is a 160x90 source in a 320x320 destination: contain gives a
        // 320x180 image, leaving 70 black lines above and below it.
        IDirect3DSurface9* target = nullptr;
        check(SUCCEEDED(destination_chain(Role::Main)->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &target)),
              "main destination back buffer");
        check(read_pixel(device, target, 10, 5) == 0, "letterbox bar is cleared to black");
        check(read_pixel(device, target, 160, 160) == 0xff0000, "main content reaches the centre");
        target->Release();
    }
    const auto presented = gd::routing::detail::present(bindings, resolution);
    check(presented.presented == 4 && presented.failed == 0, "each enabled route presents exactly once");

    // Main off with the touch output live: only the remaining routes present.
    gd::routing::Resolution partial = resolution;
    partial.routed[0] = false;
    std::array<IDirect3DSurface9*, gd::routing::role_count> partial_sources = bindings;
    partial_sources[0] = nullptr;
    partial_sources[2] = nullptr;
    check(gd::routing::detail::prepare(device, partial, error), "prepare after disabling main");
    const auto partial_result = gd::routing::detail::present(partial_sources, partial);
    check(partial_result.presented == 2 && partial_result.failed == 0, "disabled routes are never presented");
    check(gd::routing::detail::cadence_role(partial) == Role::Touch, "touch takes over the cadence");

    // All off: a valid mode that presents nothing and paces instead.
    gd::routing::Resolution none;
    check(gd::routing::detail::prepare(device, none, error), "all-off prepares successfully");
    std::array<IDirect3DSurface9*, gd::routing::role_count> empty{};
    const auto idle = gd::routing::detail::present(empty, none);
    check(idle.presented == 0 && idle.copied == 0 && idle.failed == 0, "all-off presents nothing");

    // Reset: destinations must be released first and rebuilt afterwards.
    check(gd::routing::detail::prepare(device, resolution, error, {host}), "prepare before reset");
    gd::routing::detail::release();
    check(!gd::routing::detail::prepared() && destination_chain(Role::Main) == nullptr, "release drops chains");
    check(SUCCEEDED(device->ResetEx(&pp, nullptr)), "device ResetEx");
    check(gd::routing::detail::prepare(device, resolution, error, {host}), "prepare after reset");
    check(destination_window(Role::Main) == host, "reset reuses game HWND");
    const auto after_reset = gd::routing::detail::present(bindings, resolution);
    check(after_reset.presented == 4, "routing survives a device reset");

    // Failure cleanup: no device means no presentation and no crash.
    gd::routing::detail::release();
    check(!gd::routing::detail::prepare(nullptr, resolution, error), "prepare without a device fails");
    check(gd::routing::detail::present(bindings, resolution).presented == 0, "unprepared present is a no-op");
    gd::routing::detail::release();

    for (auto& source : sources) {
        if (source.chain) {
            source.chain->Release();
            source.chain = nullptr;
        }
        if (source.surface) {
            source.surface->Release();
            source.surface = nullptr;
        }
    }
    device->Release();
    factory->Release();
    DestroyWindow(host);
    puts("PASS: real D3D routed presentation (four roles including touch, fake-chain and real-chain sources, "
         "colour/geometry readback, main-off, all-off, reset and failure cleanup)");
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    gd::self = GetModuleHandleW(nullptr);
    try {
        if (argc == 2 && !wcscmp(argv[1], L"--test-parse")) {
            parse_test();
            return 0;
        }
        if (argc == 2 && !wcscmp(argv[1], L"--test-policy")) {
            policy_test();
            return 0;
        }
        if (argc == 2 && !wcscmp(argv[1], L"--test-resolve")) {
            resolve_test();
            return 0;
        }
        if (argc == 2 && !wcscmp(argv[1], L"--test-input")) {
            input_test();
            return 0;
        }
        if (argc == 2 && !wcscmp(argv[1], L"--test-routing-d3d")) {
            d3d_test();
            return 0;
        }
        if (argc == 2 && !wcscmp(argv[1], L"--test-exclusive-d3d")) {
            exclusive_d3d_test();
            return 0;
        }
        fprintf(stderr,
                "usage: gd-routing-test "
                "--test-parse|--test-policy|--test-resolve|--test-input|--test-routing-d3d|--test-exclusive-d3d\n");
        return 2;
    } catch (const std::exception& e) {
        fprintf(stderr, "FAIL: %s\n", e.what());
        return 1;
    }
}
