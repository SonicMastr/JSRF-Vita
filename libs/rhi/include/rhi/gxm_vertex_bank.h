#pragma once
// M16-D3/D8: offline GXP entries. The generated bank has static lifetime;
// game microcode and compiled binaries remain private build artifacts.
#include <cstddef>
#include <cstdint>

namespace rhi {
struct GxmVertexBankEntry {
    const uint32_t* words = nullptr;
    size_t word_count = 0;
    const uint8_t* gxp = nullptr;
    size_t gxp_bytes = 0;
};
struct GxmVertexBank {
    const GxmVertexBankEntry* entries = nullptr;
    size_t count = 0;
};
} // namespace rhi
