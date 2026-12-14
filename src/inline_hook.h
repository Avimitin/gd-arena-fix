#pragma once
#include "mod.h"
#include <bit>
#include <memory>
#include <type_traits>

namespace gd {
inline thread_local uintptr_t current_inline_param = 0;
struct InlineContext {
    uint64_t r15, r14, r13, r12, r11, r10, r9, r8, rdi, rsi, rbx, rdx, rcx, rax, flags, rbp, ip;
    uintptr_t native_rsp() const {
        return reinterpret_cast<uintptr_t>(&ip) + sizeof(ip);
    }
    size_t index() const noexcept {
        return current_inline_param;
    }
    uint8_t* ymm(unsigned reg) {
        return reinterpret_cast<uint8_t*>(this) - 512 + reg * 32;
    }
    void cmp32(uint32_t a, uint32_t b) {
        const uint32_t r = a - b;
        flags = (flags & ~0x8d5ULL) | uint64_t(a < b) | (std::popcount(r & 255) % 2 == 0 ? 4 : 0) | ((a ^ b ^ r) & 16) |
                (r == 0 ? 64 : 0) | ((r >> 31) << 7) | ((((a ^ b) & (a ^ r)) >> 31) << 11);
    }
    void step32(uint32_t res, bool dec = false) {
        const uint32_t prev = dec ? res + 1 : res - 1;
        flags = (flags & ~0x8d4ULL) | (std::popcount(res & 255) % 2 == 0 ? 4 : 0) | ((prev ^ res) & 16) |
                (res == 0 ? 64 : 0) | ((res >> 31) << 7) | (uint64_t(prev == (dec ? 0x80000000U : 0x7fffffffU)) << 11);
    }
};
using InlineHandler = void (*)(InlineContext&);
struct InlineHook {
    const target::Site* site;
    InlineHandler handler;
    uintptr_t param = 0;
};
struct FreeBridge {
    void operator()(void* p) const;
};
struct InlineBridge {
    std::unique_ptr<void, FreeBridge> memory;
    std::vector<uint8_t> replacement;
};
InlineBridge prepare_inline_hook(const InlineHook& hook);
void* allocate_code_near(void* target, const void* code, size_t bytes);

template <class Item> const target::Site& item_site(const Item& item) {
    if constexpr (std::is_pointer_v<Item>)
        return *item;
    else if constexpr (requires { item.site; })
        return item.site;
    else
        return item;
}
template <class Range> size_t resolve_site(const InlineContext& c, const Range& list) {
    auto is_site = [&](size_t i) {
        const auto& s = item_site(list[i]);
        return c.ip == reinterpret_cast<uintptr_t>(at(s.address)) + s.signature.length;
    };
    if (current_inline_param && current_inline_param <= list.size() && is_site(current_inline_param - 1))
        return current_inline_param - 1;
    for (size_t i = 0; i < list.size(); ++i)
        if (is_site(i))
            return i;
    return list.size();
}
template <class Range> void bind_sites(std::vector<InlineHook>& out, const Range& list, InlineHandler handler) {
    out.reserve(out.size() + list.size());
    for (size_t i = 0; i < list.size(); ++i)
        out.push_back({&item_site(list[i]), handler, i + 1});
}
struct PatchRange {
    uintptr_t address;
    size_t size;
};
void require_disjoint_patches(std::vector<PatchRange> ranges);
} // namespace gd
