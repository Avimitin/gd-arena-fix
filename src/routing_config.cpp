#include "routing.h"
#include <cstdio>
#include <cwchar>
#include <map>
#include <mutex>

namespace gd::routing {
namespace {
struct State {
    std::mutex lock;
    Config config;
    bool requested = false;
    std::string error;
};
State state;

std::wstring trim(std::wstring text) {
    const auto space = [](wchar_t c) { return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n'; };
    while (!text.empty() && space(text.front()))
        text.erase(text.begin());
    while (!text.empty() && space(text.back()))
        text.pop_back();
    return text;
}
struct CaseInsensitive {
    bool operator()(const std::wstring& a, const std::wstring& b) const {
        return _wcsicmp(a.c_str(), b.c_str()) < 0;
    }
};
using Section = std::map<std::wstring, std::wstring, CaseInsensitive>;
// Reads a whole profile section so that an empty value ("Enabled=") is
// distinguishable from a missing key, and duplicate keys are rejected instead
// of silently picking one.
bool read_section(const wchar_t* path, const wchar_t* section, Section& out, std::string& error) {
    out.clear();
    std::vector<wchar_t> buffer(4096);
    DWORD copied = 0;
    for (unsigned attempt = 0; attempt < 4; ++attempt) {
        copied = GetPrivateProfileSectionW(section, buffer.data(), DWORD(buffer.size()), path);
        if (copied + 2 < buffer.size())
            break;
        buffer.resize(buffer.size() * 4);
    }
    if (copied + 2 >= buffer.size()) {
        error = "profile section is too large";
        return false;
    }
    if (!copied)
        return true; // absent section: all keys are missing
    const wchar_t* cursor = buffer.data();
    while (*cursor) {
        const std::wstring entry = cursor;
        cursor += entry.size() + 1;
        const auto equals = entry.find(L'=');
        if (equals == std::wstring::npos) {
            error = "profile section contains a line without '='";
            return false;
        }
        const std::wstring key = trim(entry.substr(0, equals));
        const std::wstring value = trim(entry.substr(equals + 1));
        if (key.empty()) {
            error = "profile section contains an empty key";
            return false;
        }
        if (out.find(key) != out.end()) {
            std::string narrow;
            for (wchar_t c : key)
                narrow.push_back(c < 128 ? char(c) : '?');
            error = "duplicate profile key " + narrow;
            return false;
        }
        out.emplace(key, value);
    }
    return true;
}
const wchar_t* environment_prefix(const wchar_t* section) {
    if (!wcscmp(section, L"outputs"))
        return L"Outputs";
    if (!wcscmp(section, L"output.main"))
        return L"OutputMain";
    if (!wcscmp(section, L"output.left"))
        return L"OutputLeft";
    if (!wcscmp(section, L"output.right"))
        return L"OutputRight";
    if (!wcscmp(section, L"output.touch"))
        return L"OutputTouch";
    return nullptr;
}
// Environment overrides are GDMOD_<Section>_<Key> and take precedence over the
// INI, per key.
bool lookup(const wchar_t* section, const Section& values, const wchar_t* key, std::wstring& value, bool& present,
            std::string& error) {
    present = false;
    const wchar_t* prefix = environment_prefix(section);
    if (prefix) {
        wchar_t environment[128];
        swprintf_s(environment, L"GDMOD_%s_%s", prefix, key);
        const DWORD required = GetEnvironmentVariableW(environment, nullptr, 0);
        if (required) {
            std::vector<wchar_t> buffer(required);
            const DWORD written = GetEnvironmentVariableW(environment, buffer.data(), required);
            if (!written || written >= required) {
                error = "environment value cannot be read";
                return false;
            }
            value.assign(buffer.data(), written);
            present = true;
            return true;
        }
    }
    const auto found = values.find(key);
    if (found == values.end())
        return true;
    value = found->second;
    present = true;
    return true;
}
bool required_value(const wchar_t* section, const Section& values, const wchar_t* key, std::string_view name,
                    std::wstring& value, std::string& error) {
    bool present = false;
    if (!lookup(section, values, key, value, present, error))
        return false;
    if (!present) {
        error = std::string(name) + " is missing";
        return false;
    }
    if (value.empty()) {
        error = std::string(name) + " is empty";
        return false;
    }
    return true;
}
bool parse_bool(const std::wstring& text, bool& value, std::string_view name, std::string& error) {
    if (text == L"0") {
        value = false;
        return true;
    }
    if (text == L"1") {
        value = true;
        return true;
    }
    if (text.empty()) {
        error = std::string(name) + " is empty; expected 0 or 1";
        return false;
    }
    error = std::string(name) + " must be exactly 0 or 1";
    return false;
}
bool parse_signed(const std::wstring& text, int low, int high, int& value, std::string_view name, std::string& error) {
    if (text.empty() || text.size() > 11) {
        error = std::string(name) + " is not a signed decimal integer";
        return false;
    }
    size_t index = 0;
    bool negative = false;
    if (text[0] == L'+' || text[0] == L'-') {
        negative = text[0] == L'-';
        index = 1;
    }
    if (index == text.size()) {
        error = std::string(name) + " is not a signed decimal integer";
        return false;
    }
    long long result = 0;
    for (; index < text.size(); ++index) {
        const wchar_t c = text[index];
        if (c < L'0' || c > L'9') {
            error = std::string(name) + " is not a signed decimal integer";
            return false;
        }
        result = result * 10 + (c - L'0');
        if (result > 0x7fffffffLL) {
            error = std::string(name) + " overflows a 32-bit signed integer";
            return false;
        }
    }
    if (negative)
        result = -result;
    if (result < low || result > high) {
        error = std::string(name) + " is out of range";
        return false;
    }
    value = static_cast<int>(result);
    return true;
}
bool parse_unsigned(const std::wstring& text, unsigned high, unsigned& value, std::string_view name,
                    std::string& error) {
    if (text.empty() || text.size() > 10) {
        error = std::string(name) + " is not an unsigned decimal integer";
        return false;
    }
    unsigned long long result = 0;
    for (wchar_t c : text) {
        if (c < L'0' || c > L'9') {
            error = std::string(name) + " is not an unsigned decimal integer";
            return false;
        }
        result = result * 10 + unsigned(c - L'0');
        if (result > 0xffffffffULL) {
            error = std::string(name) + " overflows a 32-bit unsigned integer";
            return false;
        }
    }
    if (result > high) {
        error = std::string(name) + " is out of range";
        return false;
    }
    value = static_cast<unsigned>(result);
    return true;
}
} // namespace

const char* role_name(Role role) {
    switch (role) {
    case Role::Main:
        return "main";
    case Role::Left:
        return "left";
    case Role::Right:
        return "right";
    case Role::Touch:
        return "touch";
    }
    return "unknown";
}
const wchar_t* role_section(Role role) {
    switch (role) {
    case Role::Main:
        return L"output.main";
    case Role::Left:
        return L"output.left";
    case Role::Right:
        return L"output.right";
    case Role::Touch:
        return L"output.touch";
    }
    return L"output.main";
}
SelectorKind classify_selector(const std::wstring& text) {
    if (!_wcsicmp(text.c_str(), L"primary"))
        return SelectorKind::Primary;
    constexpr wchar_t device_prefix[] = L"\\\\.\\DISPLAY";
    const size_t prefix_length = std::size(device_prefix) - 1;
    if (text.size() > prefix_length && !_wcsnicmp(text.c_str(), device_prefix, prefix_length)) {
        size_t index = prefix_length;
        if (index + 1 == text.size() && text[index] == L'0')
            return SelectorKind::Invalid; // \\.\DISPLAY0 never exists
        for (; index < text.size(); ++index)
            if (text[index] < L'0' || text[index] > L'9')
                return SelectorKind::Invalid;
        return SelectorKind::Device;
    }
    if (text.size() > 4 && !wcsncmp(text.c_str(), L"\\\\?\\", 4))
        return SelectorKind::Target;
    return SelectorKind::Invalid;
}

bool parse_config(const wchar_t* ini_path, Config& out, std::string& error) {
    out = Config{};
    error.clear();
    Section outputs;
    if (!read_section(ini_path, L"outputs", outputs, error))
        return false;
    std::wstring text;
    bool present = false;
    if (!lookup(L"outputs", outputs, L"Enabled", text, present, error))
        return false;
    if (!present) {
        // Routing is opt-in; an absent section or key keeps legacy
        // presentation and no other new-mode key is interpreted.
        out.enabled = false;
        return true;
    }
    if (!parse_bool(text, out.enabled, "outputs.Enabled", error))
        return false;
    if (!out.enabled)
        return true; // legacy mode keeps every other key inert.
    if (!lookup(L"outputs", outputs, L"CustomRouting", text, present, error) ||
        (present && !parse_bool(text, out.custom_routing, "outputs.CustomRouting", error)))
        return false;
    if (!out.custom_routing)
        return true; // Spice2x owns output, so saved cabinet assignments are inactive.
    if (!lookup(L"outputs", outputs, L"ForceResultLive2D", text, present, error) ||
        (present && !parse_bool(text, out.force_result_live2d, "outputs.ForceResultLive2D", error)))
        return false;
    if (!lookup(L"outputs", outputs, L"MissingMonitor", text, present, error))
        return false;
    if (!present) {
        out.missing_monitor_primary = false; // documented default: disable
    } else if (text.empty()) {
        error = "outputs.MissingMonitor is empty; expected disable or primary";
        return false;
    } else if (!_wcsicmp(text.c_str(), L"disable")) {
        out.missing_monitor_primary = false;
    } else if (!_wcsicmp(text.c_str(), L"primary")) {
        out.missing_monitor_primary = true;
    } else {
        error = "outputs.MissingMonitor must be disable or primary";
        return false;
    }
    for (unsigned index = 0; index < role_count; ++index) {
        const auto role = Role(index);
        auto& route = out.routes[index];
        const wchar_t* section_name = role_section(role);
        const auto name = [role](const char* key) { return std::string(role_name(role)) + "." + key; };
        Section values;
        if (!read_section(ini_path, section_name, values, error))
            return false;
        if (!lookup(section_name, values, L"Enabled", text, present, error))
            return false;
        if (!present) {
            route.enabled = false;
            continue; // an absent route flag keeps the route off.
        }
        if (!parse_bool(text, route.enabled, name("Enabled"), error))
            return false; // an explicit empty value is rejected, never defaulted.
        if (!route.enabled)
            continue; // disabled routes are inert, including stale rectangles.
        if (!lookup(section_name, values, L"Mode", text, present, error))
            return false;
        if (present) {
            if (!_wcsicmp(text.c_str(), L"exclusive"))
                route.mode = OutputMode::Exclusive;
            else if (_wcsicmp(text.c_str(), L"borderless")) {
                error = name("Mode") + " must be borderless or exclusive";
                return false;
            }
        }
        if (route.mode == OutputMode::Exclusive) {
            if (!lookup(section_name, values, L"Refresh", text, present, error))
                return false;
            if (present && !parse_unsigned(text, 1000, route.refresh, name("Refresh"), error))
                return false;
        }
        if (!required_value(section_name, values, L"Monitor", name("Monitor"), route.monitor, error))
            return false;
        if (classify_selector(route.monitor) == SelectorKind::Invalid) {
            error = name("Monitor") + " must be primary, \\\\.\\DISPLAYn or a display interface path";
            return false;
        }
        if (!lookup(section_name, values, L"X", text, present, error))
            return false;
        if (present && !parse_signed(text, -65536, 65536, route.x, name("X"), error))
            return false;
        if (!lookup(section_name, values, L"Y", text, present, error))
            return false;
        if (present && !parse_signed(text, -65536, 65536, route.y, name("Y"), error))
            return false;
        if (route.mode == OutputMode::Exclusive && (route.x || route.y)) {
            error = name("X/Y") + " must be zero for exclusive fullscreen";
            return false;
        }
        if (!lookup(section_name, values, L"Width", text, present, error))
            return false;
        if (present && !parse_unsigned(text, 16384, route.width, name("Width"), error))
            return false;
        if (!lookup(section_name, values, L"Height", text, present, error))
            return false;
        if (present && !parse_unsigned(text, 16384, route.height, name("Height"), error))
            return false;
        if ((route.width == 0) != (route.height == 0)) {
            error = name("Width") + "/" + name("Height") + " must both be zero or both be positive";
            return false;
        }
        if (!lookup(section_name, values, L"Fit", text, present, error))
            return false;
        if (present) {
            if (!_wcsicmp(text.c_str(), L"contain"))
                route.stretch = false;
            else if (!_wcsicmp(text.c_str(), L"stretch"))
                route.stretch = true;
            else {
                error = name("Fit") + " must be contain or stretch";
                return false;
            }
        }
        // Routed per-side character preference. Only the two side routes carry
        // it; main and touch keep showing their content. Absent means enabled.
        // An environment read failure must fail the parse, never fall through
        // as "key absent".
        if (role == Role::Left || role == Role::Right) {
            if (!lookup(section_name, values, L"RenderLive2D", text, present, error))
                return false;
            if (present && !parse_bool(text, route.render_live2d, name("RenderLive2D"), error))
                return false;
        }
    }
    return true;
}

bool load(const wchar_t* ini_path) {
    Config parsed;
    std::string error;
    const bool ok = parse_config(ini_path, parsed, error);
    std::lock_guard<std::mutex> guard(state.lock);
    state.requested = ok && parsed.enabled && parsed.custom_routing;
    state.config = ok ? parsed : Config{};
    state.error = ok ? std::string() : error;
    if (!ok) {
        // A malformed routed configuration must fail initialization rather
        // than fall back to visible native outputs that look configured.
        log("ERROR: output routing configuration rejected: %s", error.c_str());
        return false;
    }
    if (!parsed.enabled) {
        log("Plugin disabled: Spice2x manages output");
        return true;
    }
    log("Output managed by %s", parsed.custom_routing ? "GD Arena Fix" : "Spice2x");
    if (!parsed.custom_routing)
        return true;
    for (unsigned index = 0; index < role_count; ++index) {
        const auto& route = parsed.routes[index];
        if (!route.enabled)
            continue;
        log("Output route %s: monitor=%ls x=%d y=%d size=%ux%u fit=%s render_live2d=%d mode=%s refresh=%u",
            role_name(Role(index)), route.monitor.c_str(), route.x, route.y, route.width, route.height,
            route.stretch ? "stretch" : "contain", route.render_live2d ? 1 : 0,
            route.mode == OutputMode::Exclusive ? "exclusive" : "borderless", route.refresh);
    }
    return true;
}
const Config& config() {
    return state.config;
}
bool requested() {
    return state.requested;
}
bool suppress_live2d_draw(Role role) {
    // Only the two side screens own a character draw group; main (group 0),
    // touch (group 3) and the two compose canvases (groups 4/5) are never
    // gated. Derived from configuration so a missing monitor keeps rendering,
    // and inert in legacy mode where the [display] switches decide instead.
    if (role != Role::Left && role != Role::Right)
        return false;
    if (!state.requested)
        return false;
    const auto& route = state.config.routes[unsigned(role)];
    if (route.enabled)
        return !route.render_live2d;
    // Delta reuses group 1 for the character behind the main results.
    // Retain only that callback. No monitor, window or side copies are needed.
    return !(role == Role::Left && state.config.force_result_live2d);
}
bool characters_shown(Role role) {
    return !suppress_live2d_draw(role);
}
bool suppress_side_compositing(Role role) {
    if (role != Role::Left && role != Role::Right)
        return false;
    // Configuration only: a missing monitor must not look like a disabled side.
    return state.requested && !state.config.routes[unsigned(role)].enabled;
}
const std::string& last_error() {
    return state.error;
}
} // namespace gd::routing
