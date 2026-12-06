#pragma once
#include <windows.h>

namespace gd {
void prepare_overlay_pointer(void* wrapped_present);
struct OverlayPointer {
    HWND focus, output;
    RECT content;
    unsigned width, height;
};
// Valid only inside the host's wrapped Main Present on this thread.
extern thread_local const OverlayPointer* active_overlay_pointer;
} // namespace gd
