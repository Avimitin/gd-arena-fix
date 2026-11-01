#include "routing_bootstrap.h"

namespace gd::routing {
namespace {
// Preferred VAs recorded at configuration time; every comparison below goes
// through at() so the bootstrap keeps working under ASLR.
uintptr_t literal_va = 0;
uintptr_t topology_return_va = 0;
uintptr_t style_return_va = 0;
bool configured = false;
} // namespace

bool image_contains(const void* pointer) {
    if (!game || !pointer)
        return false;
    auto base = reinterpret_cast<const uint8_t*>(game);
    auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE)
        return false;
    auto nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE)
        return false;
    const auto address = reinterpret_cast<uintptr_t>(pointer);
    const auto start = reinterpret_cast<uintptr_t>(base);
    return address >= start && address < start + nt->OptionalHeader.SizeOfImage;
}

void configure_window_option(uintptr_t literal, uintptr_t topology_return, uintptr_t style_return) {
    literal_va = literal;
    topology_return_va = topology_return;
    style_return_va = style_return;
    configured = true;
}

void clear_window_option() {
    literal_va = topology_return_va = style_return_va = 0;
    configured = false;
}

bool window_option_configured() {
    return configured;
}

bool authorize_window_option(const void* name, uintptr_t return_address) {
    if (!configured || !game)
        return false;
    // Exact literal pointer and exact verified return site, both relocated.
    // Comparing the preferred VAs here would silently fail under ASLR.
    if (name != at(literal_va))
        return false;
    const uintptr_t topology = reinterpret_cast<uintptr_t>(at(topology_return_va));
    const uintptr_t style = reinterpret_cast<uintptr_t>(at(style_return_va));
    return return_address == topology || return_address == style;
}
} // namespace gd::routing
