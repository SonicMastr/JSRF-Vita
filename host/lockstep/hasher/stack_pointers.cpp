#include "stack_pointers.h"

#include <cstring>

namespace host::lockstep {

uint32_t normalize_stack_pointer(uint32_t dword) {
    if (dword - kStackWindowLow >= kStackWindowHigh - kStackWindowLow) return dword;
    const uint32_t depth = (0x10000u - (dword & 0xFFFFu)) & 0xFFFFu;   // distance below the next 64 KB boundary
    return depth <= kStackBand ? (0xC0000000u | depth) : dword;
}

void normalize_stack_pointers(uint8_t* bytes, size_t size) {
    for (size_t offset = 0; offset + 4 <= size; offset += 4) {
        uint32_t dword;
        std::memcpy(&dword, bytes + offset, 4);
        const uint32_t normalized = normalize_stack_pointer(dword);
        if (normalized != dword) std::memcpy(bytes + offset, &normalized, 4);
    }
}

}  // namespace host::lockstep
