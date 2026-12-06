#include "spice_launch.h"
#include <algorithm>

namespace editor {
namespace {
using View = std::string_view;
View trim(View value) {
    const auto first = value.find_first_not_of(" \t\r");
    return first == View::npos ? View{} : value.substr(first, value.find_last_not_of(" \t\r") - first + 1);
}
bool digits(View value) {
    return !value.empty() && value.size() <= 5 && value.find_first_not_of("0123456789") == View::npos;
}
// The report and clipboard may be shared. Return only known flag names,
// numeric display settings and the plugin's own basename.
void record(DiagnosticFacts& facts, View name, View value, View source = {}) {
    if (name.starts_with("sp2x-"))
        name.remove_prefix(5);
    if (name == "dxmainadapter")
        name = "monitor";
    if (name == "9on12")
        name = "dx9on12";
    if (name == "k" || name == "z") {
        if (value.size() >= 2 && value.front() == '"' && value.back() == '"')
            value = value.substr(1, value.size() - 2);
        value.remove_prefix(value.find_last_of("/\\") + 1);
        if (lower(std::wstring(value.begin(), value.end())) != L"gd-arena-fix.dll")
            return;
        value = "gd-arena-fix.dll";
    } else if (name == "graphics-force-refresh" || name == "graphics-force-refresh-sub" || name == "gdalayout" ||
               name == "monitor" || name == "vsyncbuffer") {
        if (!digits(value))
            return;
    } else if (name == "forceres" || name == "forceressub" || name == "changeres" || name == "wsize") {
        const auto comma = value.find(',');
        if (comma == View::npos || !digits(value.substr(0, comma)) || !digits(value.substr(comma + 1)))
            return;
    } else if (name == "mainmonitor") {
        constexpr View prefix = R"(\\.\DISPLAY)";
        if (!value.starts_with(prefix) || !digits(value.substr(prefix.size())))
            return;
    } else {
        constexpr View switches[]{"w",
                                  "graphics-force-single-adapter",
                                  "gdaonewindow",
                                  "overlaydisable",
                                  "nod3d9devhook",
                                  "dx9on12",
                                  "nvprofile",
                                  "forceresswap",
                                  "cmdoverride",
                                  "gdnoframelimiter"};
        if (!value.empty() || std::find(std::begin(switches), std::end(switches), name) == std::end(switches))
            return;
    }
    const std::wstring flag(name.begin(), name.end()), setting(value.begin(), value.end());
    if (source.empty()) {
        facts.try_emplace(L"flag." + flag, setting);
    } else {
        facts[L"flag." + flag] = setting;
        facts[L"flagSource." + flag] = std::wstring(source.begin(), source.end());
    }
}
} // namespace
void SpiceLaunchOptions::read(View line, DiagnosticFacts& facts) {
    const auto text = trim(line);
    if (text.ends_with("I:launcher: arguments:")) {
        in_arguments = true;
        facts[L"spiceArguments"] = L"1";
        return;
    }
    if (in_arguments && !line.empty() && (line.front() == ' ' || line.front() == '\t') && text.starts_with('-')) {
        const auto end = text.find_first_of(" \t");
        record(facts, text.substr(1, end == View::npos ? end : end - 1),
               end == View::npos ? View{} : trim(text.substr(end)));
        return;
    }
    in_arguments = false;
    constexpr View marker = "W:launcher: multiple values for -";
    const auto pos = text.find(marker);
    if (pos == View::npos)
        return;
    const auto detail = text.substr(pos + marker.size());
    const auto comma = detail.find(", ");
    if (comma == View::npos)
        return;
    const auto result = detail.substr(comma + 2);
    for (const auto& [prefix, source] : {std::pair<View, View>{"command line args take precedence: ", "cli"},
                                         {"spicecfg values take precedence: ", "cfg"}})
        if (result.starts_with(prefix))
            record(facts, detail.substr(0, comma), trim(result.substr(prefix.size())), source);
}
} // namespace editor
