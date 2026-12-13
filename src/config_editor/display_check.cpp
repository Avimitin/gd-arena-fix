#include "display_check.h"
#include <wrl/client.h>

namespace editor {
std::vector<Monitor> probe_displays() {
    auto displays = monitors();
    Microsoft::WRL::ComPtr<IDirect3D9Ex> factory;
    if (SUCCEEDED(Direct3DCreate9Ex(D3D_SDK_VERSION, &factory))) {
        for (auto& monitor : displays)
            monitor.modes = gd::display::enumerate(factory.Get(), monitor.device);
    }
    return displays;
}
namespace {
std::wstring rate(unsigned hz) {
    return std::to_wstring(hz) + L" Hz";
}
std::wstring description(unsigned w, unsigned h, unsigned hz) {
    return std::to_wstring(w) + L"×" + std::to_wstring(h) + L" @ " + rate(hz);
}
const D3DDISPLAYMODEEX* alternative(const Monitor& monitor, unsigned width, unsigned height, unsigned requested) {
    // Keep the selected size when possible. Prefer desktop refresh, then
    // the nearest supported rate, then the verified desktop mode.
    const auto& modes = monitor.modes;
    if (auto same = modes.find(width, height, 0))
        return same;
    const D3DDISPLAYMODEEX* best = nullptr;
    auto distance = [requested](UINT hz) { return hz > requested ? hz - requested : requested - hz; };
    for (const auto& mode : modes.progressive) {
        if (mode.Width == width && mode.Height == height && mode.RefreshRate <= 1000 &&
            (!best || distance(mode.RefreshRate) < distance(best->RefreshRate)))
            best = &mode;
    }
    if (best)
        return best;
    return modes.find(monitor.bounds.right - monitor.bounds.left, monitor.bounds.bottom - monitor.bounds.top, 0);
}
} // namespace
DisplayCheck check_displays(const Model& model, const std::vector<Monitor>& displays) {
    DisplayCheck result;
    const bool routed = model.needs_routing();
    bool has_output = false;
    // Match the DLL's cadence priority. Slower secondary screens do not
    // determine the game clock.
    for (std::wstring role : {L"main", L"touch", L"left", L"right"}) {
        const auto prefix = L"output." + role + L".";
        if (!model.on(prefix + L"enabled"))
            continue;
        const auto selector = model.get(prefix + L"monitor");
        auto monitor = match_monitor(displays, selector);
        if (!monitor) {
            if (lower(model.get(L"outputs.missingmonitor")) == L"primary")
                monitor = match_monitor(displays, L"primary");
            result.issues.push_back({monitor ? L"fallbackDisplay" : L"missingDisplay", role, selector});
            if (!monitor)
                continue;
        }
        const bool cadence = !has_output;
        has_output = true;
        const auto& modes = monitor->modes;
        const auto& rect = monitor->bounds;
        const unsigned dw = rect.right - rect.left, dh = rect.bottom - rect.top;
        unsigned hz = modes.desktop.RefreshRate;
        const bool exclusive = routed && lower(model.get(prefix + L"mode")) == L"exclusive";
        if (!hz || (exclusive && !modes.complete)) {
            result.issues.push_back({L"unknownModes", role, monitor->device});
            continue;
        }
        if (exclusive) {
            auto read = [&](const wchar_t* key, unsigned fallback) {
                const auto value = std::stoul(model.get(prefix + key));
                return value ? unsigned(value) : fallback;
            };
            const auto width = read(L"width", dw), height = read(L"height", dh);
            hz = read(L"refresh", hz);
            if (!modes.find(width, height, hz)) {
                result.blocked = true;
                DisplayIssue issue{L"unsupportedMode",
                                   role,
                                   monitor->device,
                                   description(width, height, hz),
                                   L"",
                                   description(dw, dh, modes.desktop.RefreshRate)};
                if (const auto choice = alternative(*monitor, width, height, hz)) {
                    hz = choice->RefreshRate;
                    issue.suggested = description(choice->Width, choice->Height, hz);
                    if (choice->Width != width || choice->Height != height) {
                        result.changes[prefix + L"width"] = L"0";
                        result.changes[prefix + L"height"] = L"0";
                    }
                    result.changes[prefix + L"refresh"] = std::to_wstring(hz);
                } else {
                    result.fixable = false;
                }
                result.issues.push_back(issue);
            }
        }
        const auto timing = std::stoul(model.get(L"display.refresh"));
        if (cadence && timing > hz) {
            result.issues.push_back({L"timingMismatch", role, monitor->device, rate(timing), rate(hz)});
            if (hz >= 60)
                result.changes[L"display.refresh"] = std::to_wstring(hz);
        }
    }
    if (!has_output) {
        result.blocked = true;
        result.fixable = false;
        result.issues.push_back({L"noOutputs", L"main"});
    }
    return result;
}
} // namespace editor
