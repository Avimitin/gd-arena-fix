#include "mod.h"
#include "overlay_pointer.h"
#include "routing.h"

namespace gd {
thread_local const OverlayPointer* active_overlay_pointer = nullptr;
namespace {
bool owns_pointer(const OverlayPointer& route) {
    const HWND foreground = GetForegroundWindow();
    return foreground == route.output || IsChild(route.output, foreground);
}

HWND WINAPI overlay_foreground() {
    const auto* route = active_overlay_pointer;
    return route && owns_pointer(*route) ? route->focus : GetForegroundWindow();
}

BOOL WINAPI overlay_screen_to_client(HWND window, POINT* point) {
    const auto* route = active_overlay_pointer;
    if (!point || !route || window != route->focus || !owns_pointer(*route))
        return ScreenToClient(window, point);

    // All window coordinates below use the caller's DPI context. The content
    // rectangle belongs to the destination swapchain and is in physical pixels.
    RECT source{}, visible{};
    POINT client = *point, pixel{};
    if (!GetClientRect(window, &source) || !GetClientRect(route->output, &visible) ||
        !ScreenToClient(route->output, &client))
        return FALSE;
    if (!routing::map_pointer(visible, route->width, route->height, client, pixel) ||
        !routing::map_pointer(route->content, source.right, source.bottom, pixel, *point))
        *point = {-32768, -32768};
    return TRUE;
}
} // namespace

void prepare_overlay_pointer(void* wrapped_present) {
    // Adapt only the host that owns the wrapped chain. Other modules and
    // calls outside its routed Present keep the normal Win32 input path.
    HMODULE host = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(wrapped_present), &host) ||
        host != GetModuleHandleW(nullptr))
        return;
    void** foreground = import_slot(host, "GetForegroundWindow");
    void** coordinates = import_slot(host, "ScreenToClient");
    if (!foreground || !coordinates)
        return;
    if (*foreground == reinterpret_cast<void*>(overlay_foreground) &&
        *coordinates == reinterpret_cast<void*>(overlay_screen_to_client))
        return;
    if (*foreground != reinterpret_cast<void*>(GetForegroundWindow) ||
        *coordinates != reinterpret_cast<void*>(ScreenToClient))
        return;
    void* convert = reinterpret_cast<void*>(overlay_screen_to_client);
    void* focus = reinterpret_cast<void*>(overlay_foreground);
    if (write_memory(coordinates, &convert, sizeof(convert))) {
        if (write_memory(foreground, &focus, sizeof(focus)))
            return;
        convert = reinterpret_cast<void*>(ScreenToClient);
        write_memory(coordinates, &convert, sizeof(convert));
    }
    log("WARNING: Spice overlay mouse mapping could not be initialized");
}
} // namespace gd
