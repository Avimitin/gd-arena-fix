#include "diagnose.h"
#include "spice_launch.h"
#include <nvapi.h>
#include <NvApiDriverSettings.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <sstream>

namespace editor {
namespace {

// Keep support reports bounded and free of command lines, card IDs and server URLs.
// Spice puts launch options near the beginning. The plugin appends timing samples at the end.
template <typename Parse> bool read_log(const Path& path, bool include_header, Parse parse) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    const std::streamoff size = in.tellg();
    if (size < 0)
        return false;
    auto range = [&](std::streamoff start, std::streamoff length, bool complete_end, bool partial_start) {
        std::string bytes(static_cast<size_t>(length), '\0');
        in.clear();
        in.seekg(start);
        in.read(bytes.data(), length);
        bytes.resize(static_cast<size_t>(in.gcount()));
        size_t pos = 0;
        if (partial_start) {
            pos = bytes.find('\n');
            if (pos == bytes.npos)
                return;
            ++pos;
        }
        while (pos < bytes.size()) {
            const auto end = bytes.find('\n', pos);
            if (end == bytes.npos && !complete_end)
                break;
            if (std::min(end, bytes.size()) - pos < 16384)
                parse(bytes.substr(pos, end == bytes.npos ? end : end - pos));
            if (end == bytes.npos)
                break;
            pos = end + 1;
        }
    };
    constexpr std::streamoff head = 512 * 1024, tail = 4 * 1024 * 1024;
    // A concatenated log can have its newest arguments between the head and
    // tail samples. Locate the latest bootstrap before selecting either range.
    std::streamoff start = 0;
    if (include_header && size > head + tail) {
        constexpr std::string_view marker = "I:launcher: SpiceTools Bootstrap";
        for (std::streamoff end = size; end > 0;) {
            const auto offset = std::max<std::streamoff>(0, end - head);
            const auto length = std::min<std::streamoff>(size - offset, end - offset + marker.size());
            std::string block(static_cast<size_t>(length), '\0');
            in.clear();
            in.seekg(offset);
            in.read(block.data(), length);
            const auto pos = block.rfind(marker);
            if (pos != block.npos) {
                // Include the timestamp preceding the marker, even across a block boundary.
                start = std::max<std::streamoff>(0, offset + static_cast<std::streamoff>(pos) - 128);
                break;
            }
            end = offset;
        }
    }
    if (size - start <= head + tail)
        range(start, size - start, true, start != 0);
    else {
        if (include_header)
            range(start, head, false, start != 0);
        range(size - tail, tail, true, true);
    }
    return true;
}
std::time_t modified(const Path& path) {
    WIN32_FILE_ATTRIBUTE_DATA attributes{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &attributes) ||
        (attributes.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
        return 0;
    ULARGE_INTEGER ticks{};
    ticks.LowPart = attributes.ftLastWriteTime.dwLowDateTime;
    ticks.HighPart = attributes.ftLastWriteTime.dwHighDateTime;
    constexpr auto epoch = 116444736000000000ULL;
    return ticks.QuadPart >= epoch ? static_cast<std::time_t>((ticks.QuadPart - epoch) / 10000000) : 0;
}
std::wstring date(std::time_t time) {
    std::tm local{};
    wchar_t buf[32]{};
    if (time && localtime_s(&local, &time) == 0)
        std::wcsftime(buf, std::size(buf), L"%Y-%m-%d %H:%M:%S", &local);
    return buf;
}
Path latest_spice(const Path& dir) {
    Path best;
    std::time_t newest = 0;
    for (const auto& parent : {dir, lower(dir.filename().wstring()) == L"modules" ? dir.parent_path() : dir}) {
        for (const auto name : {L"log.txt", L"spice2x.log", L"spice.log"}) {
            const Path candidate = parent / name;
            const auto stamp = modified(candidate);
            if (stamp > newest) {
                newest = stamp;
                best = candidate;
            }
        }
    }
    return best;
}
void parse_plugin_line(DiagnosticFacts& run, const std::string& s) {
    auto cfg = s.find("Config file:");
    if (cfg != s.npos || s.find("Plugin disabled:") != s.npos || s.find("DISABLED:") != s.npos ||
        s.find("ERROR: output routing configuration rejected") != s.npos) {
        run.clear();
        if (cfg == s.npos)
            run[L"stopped"] = L"1";
    }
    auto request = s.find("; requested output ");
    unsigned hz;
    if (request != s.npos && sscanf_s(s.c_str() + request, "; requested output %*ux%*u @ %u Hz", &hz) == 1)
        run[L"requested"] = std::to_wstring(hz);
    const auto exclusive = s.find("Exclusive output: ");
    if (exclusive != s.npos) {
        unsigned device, width, height, rate;
        if (sscanf_s(s.c_str() + exclusive, "Exclusive output: \\\\.\\DISPLAY%u adapter=%*u %ux%u @ %u Hz Windowed=0",
                     &device, &width, &height, &rate) == 4 &&
            s.find("Windowed=0", exclusive) != s.npos) {
            run[L"exclusive." + std::to_wstring(device)] =
                std::to_wstring(width) + L"×" + std::to_wstring(height) + L" @ " + std::to_wstring(rate) + L" Hz";
        }
    }
    const auto sample = s.find("Present callbacks ");
    double cadence;
    unsigned ready, total;
    if (sample != s.npos &&
        sscanf_s(s.c_str() + sample, "Present callbacks %lf Hz; output ready %u/%u", &cadence, &ready, &total) == 3 &&
        std::isfinite(cadence) && cadence >= 0 && cadence < 10000 && total && ready <= total) {
        wchar_t rate[24];
        swprintf_s(rate, L"%.2f", cadence);
        run[L"callback"] = rate;
        run[L"ready"] = std::to_wstring(ready);
        run[L"frames"] = std::to_wstring(total);
    }
}
void probe_logs(DiagnosticFacts& facts, const Path& spice, const Path& plugin) {
    DiagnosticFacts launch, run, mirrored;
    SpiceLaunchOptions options;
    std::time_t launch_time = 0;
    if (read_log(spice, true, [&](const std::string& s) {
            if (s.find(":launcher: SpiceTools Bootstrap") != s.npos) {
                launch.clear();
                options = {};
                mirrored.clear();
                launch_time = 0;
                std::tm start{};
                if (sscanf_s(s.c_str(), "[%d/%d/%d %d:%d:%d]", &start.tm_year, &start.tm_mon, &start.tm_mday,
                             &start.tm_hour, &start.tm_min, &start.tm_sec) == 6) {
                    start.tm_year -= 1900;
                    --start.tm_mon;
                    start.tm_isdst = -1;
                    launch_time = std::mktime(&start);
                }
            }
            if (s.find(":debughook:") != s.npos)
                parse_plugin_line(mirrored, s);
            options.read(s, launch);
            if (s.find(":nvapi: disabling max framerate") != s.npos)
                launch[L"driverRequest"] = L"1";
            auto layout = s.find("arena model: ");
            if (layout != s.npos) {
                for (const auto mode : {"four-window", "single-window", "two-window", "three-window"})
                    if (s.compare(layout + 13, strlen(mode), mode) == 0)
                        launch[L"layout"] = std::wstring(mode, mode + strlen(mode));
            }
            if (s.find("loading hook DLL") != s.npos && s.find("gd-arena-fix.dll") != s.npos)
                launch[L"loaded"] = L"1";
            unsigned rate;
            const auto override_pos = s.find("force refresh rate:");
            if (override_pos != s.npos &&
                sscanf_s(s.c_str() + override_pos, "force refresh rate: %*u => %u", &rate) == 1)
                launch[L"forced"] = std::to_wstring(rate);
            const auto d3d = s.find("D3D9Ex fullscreen display mode for adapter 0:");
            const auto hz = s.find("RefreshRate:", d3d);
            if (hz != s.npos && sscanf_s(s.c_str() + hz, "RefreshRate: %u", &rate) == 1 && rate)
                launch[L"spiceMode"] = std::to_wstring(rate);
        })) {
        facts[L"spiceFile"] = spice.wstring();
        facts[L"spiceDate"] = date(modified(spice));
        facts.insert(launch.begin(), launch.end());
    }
    const auto stamp = modified(plugin);
    if (read_log(plugin, false, [&](const std::string& line) { parse_plugin_line(run, line); })) {
        facts[L"pluginFile"] = plugin.wstring();
        facts[L"pluginDate"] = date(stamp);
        if (launch_time > 0 && stamp && stamp + 2 < launch_time) {
            facts[L"olderRun"] = L"1";
            run.clear();
        }
    }
    if (!run.contains(L"callback") && !run.contains(L"stopped") &&
        (mirrored.contains(L"callback") || mirrored.contains(L"stopped"))) {
        run = std::move(mirrored);
        facts[L"fromSpice"] = L"1";
    }
    facts.insert(run.begin(), run.end());
}

void probe_nvidia(DiagnosticFacts& facts) {
    if (NvAPI_Initialize() != NVAPI_OK)
        return;
    struct Driver {
        ~Driver() {
            NvAPI_Unload();
        }
    } driver;
    NvDRSSessionHandle session = nullptr;
    if (NvAPI_DRS_CreateSession(&session) != NVAPI_OK)
        return;
    struct Session {
        NvDRSSessionHandle h;
        ~Session() {
            NvAPI_DRS_DestroySession(h);
        }
    } cleanup{session};
    if (NvAPI_DRS_LoadSettings(session) != NVAPI_OK)
        return;
    NvDRSProfileHandle profile = nullptr;
    NVDRS_APPLICATION app{};
    app.version = NVDRS_APPLICATION_VER;
    NvAPI_UnicodeString exe{};
    constexpr wchar_t launcher[] = L"spice64.exe";
    std::copy_n(launcher, std::size(launcher), exe);
    const auto found = NvAPI_DRS_FindApplicationByName(session, exe, &profile, &app);
    if (found == NVAPI_EXECUTABLE_NOT_FOUND) {
        if (NvAPI_DRS_GetCurrentGlobalProfile(session, &profile) != NVAPI_OK)
            return;
        facts[L"nvScope"] = L"global";
    } else if (found == NVAPI_OK)
        facts[L"nvScope"] = L"spice64.exe";
    else
        return;
    NVDRS_SETTING setting{};
    setting.version = NVDRS_SETTING_VER;
    if (NvAPI_DRS_GetSetting(session, profile, FRL_FPS_ID, &setting) == NVAPI_OK &&
        setting.settingType == NVDRS_DWORD_TYPE)
        facts[L"cap"] = std::to_wstring(setting.u32CurrentValue);
    if (NvAPI_DRS_GetSetting(session, profile, VSYNCMODE_ID, &setting) == NVAPI_OK &&
        setting.settingType == NVDRS_DWORD_TYPE) {
        switch (setting.u32CurrentValue) {
        case VSYNCMODE_PASSIVE:
            facts[L"vsync"] = L"app";
            break;
        case VSYNCMODE_FORCEON:
            facts[L"vsync"] = L"on";
            break;
        case VSYNCMODE_FORCEOFF:
            facts[L"vsync"] = L"off";
            break;
        case VSYNCMODE_FLIPINTERVAL2:
            facts[L"vsync"] = L"1/2";
            break;
        case VSYNCMODE_FLIPINTERVAL3:
            facts[L"vsync"] = L"1/3";
            break;
        case VSYNCMODE_FLIPINTERVAL4:
            facts[L"vsync"] = L"1/4";
            break;
        case VSYNCMODE_VIRTUAL:
            facts[L"vsync"] = L"fast";
            break;
        }
    }
}
} // namespace
DiagnosticFacts diagnose(const Path& ini, const Path& selected_spice_log) {
    DiagnosticFacts facts;
    const auto dir = ini.parent_path();
    probe_logs(facts, selected_spice_log.empty() ? latest_spice(dir) : selected_spice_log, dir / L"gd-arena-fix.log");
    probe_nvidia(facts);
    const auto inventory = monitors();
    std::wstring desktops;
    std::map<std::wstring, DWORD> desktop_rates;
    for (const auto& monitor : inventory) {
        DEVMODEW mode{};
        mode.dmSize = sizeof(mode);
        if (!EnumDisplaySettingsW(monitor.device.c_str(), ENUM_CURRENT_SETTINGS, &mode) || mode.dmDisplayFrequency <= 1)
            continue;
        desktop_rates.emplace(monitor.device, mode.dmDisplayFrequency);
        if (!desktops.empty())
            desktops += L"\n";
        desktops += monitor.device + L" · " + std::to_wstring(mode.dmPelsWidth) + L"×" +
                    std::to_wstring(mode.dmPelsHeight) + L" @ " + std::to_wstring(mode.dmDisplayFrequency) + L" Hz";
    }
    if (!desktops.empty())
        facts[L"desktops"] = desktops;
    Model model;
    try {
        model = Model::open(ini);
    } catch (const std::exception&) {
        return facts;
    }
    if (!model.loaded.exists)
        return facts;
    facts[L"enabled"] = model.get(L"outputs.enabled");
    facts[L"target"] = model.get(L"display.refresh");
    facts[L"customRouting"] = model.get(L"outputs.customrouting");
    if (!model.on(L"outputs.enabled") || !model.on(L"outputs.customrouting"))
        return facts;
    for (auto role : {L"main", L"touch", L"left", L"right"}) {
        const std::wstring prefix = L"output." + std::wstring(role) + L".";
        if (!model.on(prefix + L"enabled"))
            continue;
        const std::wstring report = L"route." + std::wstring(role) + L".";
        const auto destination = model.get(prefix + L"monitor");
        facts[report + L"device"] = destination;
        facts[report + L"mode"] = lower(model.get(prefix + L"mode"));
        facts[report + L"hz"] = model.get(prefix + L"refresh");
        auto monitor = match_monitor(inventory, destination);
        if (!monitor && lower(model.get(L"outputs.missingmonitor")) == L"primary") {
            monitor = match_monitor(inventory, L"primary");
            if (monitor)
                facts[report + L"fallback"] = destination;
        }
        if (!monitor)
            continue;
        facts[report + L"connected"] = L"1";
        facts[report + L"device"] = monitor->device;
        if (const auto rate = desktop_rates.find(monitor->device); rate != desktop_rates.end())
            facts[report + L"desktop"] = std::to_wstring(rate->second);
    }
    return facts;
}
} // namespace editor
