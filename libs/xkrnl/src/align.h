#pragma once
// Rounding to a multiple, shared by the pool, the page allocator and the thread contexts (final M2 review, Minor 6).
// The callers keep `value + alignment` from wrapping: check a size against its upper limit before rounding it.
#include <cstdint>

namespace xkrnl::detail {

constexpr uintptr_t round_down(uintptr_t value, uintptr_t alignment) {
    return value / alignment * alignment;
}

constexpr uintptr_t round_up(uintptr_t value, uintptr_t alignment) {
    return (value + alignment - 1) / alignment * alignment;
}

}  // namespace xkrnl::detail
