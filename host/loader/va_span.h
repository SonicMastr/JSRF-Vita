#pragma once
#include <cstdint>

namespace host::loader {

// A view of guest virtual addresses [va, va + size) backed by host memory at `base`.
// In jsrf.exe base == (uint8_t*)va; tests use ordinary buffers.
struct VaSpan {
    uint8_t* base = nullptr;
    uint32_t va = 0;
    uint32_t size = 0;

    // Host pointer for the guest range [addr, addr + len), or nullptr if any part of it is outside the span.
    // The sums are done in 64 bits so a huge addr/len cannot wrap around.
    uint8_t* ptr(uint32_t addr, uint32_t len) const {
        if (addr < va || uint64_t(addr) + len > uint64_t(va) + size) return nullptr;
        return base + (addr - va);
    }
};

}  // namespace host::loader
