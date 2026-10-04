#pragma once
// Converting between host pointers and the 32-bit addresses Xbox structures hold. Every pointer xd3d8 stores in a
// guest-visible field comes from the kernel (low pool or contiguous memory), which is below 2 GB (spec M2 §4.4), so
// the address always fits; anything else is a bug and stops the process.
#include <cstdint>
#include <cstdio>
#include <cstdlib>

#include "xd3d8/d3d_types.h"

namespace xd3d8::detail {

inline DWORD guest_address(const void* p) {
    const auto value = reinterpret_cast<uintptr_t>(p);
    if (value >= 0x80000000u) {
        std::fprintf(stderr, "xd3d8: pointer %p is not a guest address (must be below 2 GB)\n", p);
        std::abort();
    }
    return DWORD(value);
}

template <typename T>
T* guest_ptr(DWORD address) {
    return reinterpret_cast<T*>(uintptr_t(address));
}

}  // namespace xd3d8::detail
