#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

namespace rhi {
// M16-D2/D8: four words per stage, two final words, count/flags,
// four texture modes, texture presence and alpha function. Numeric data
// stays uniform. Exact structural equality is required after any hash.
using GxmCombinerKey = std::array<uint32_t,42>;
struct GxmCombinerBankEntry {
    GxmCombinerKey key{};
    const uint8_t* gxp = nullptr;
    size_t gxp_bytes = 0;
};
struct GxmCombinerBank {
    const GxmCombinerBankEntry* entries = nullptr;
    size_t count = 0;
};
GxmCombinerBank compiled_gxm_combiner_bank();
} // namespace rhi
