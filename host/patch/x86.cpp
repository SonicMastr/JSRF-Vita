#include "patch/x86.h"

#include <cstring>

namespace host::patch {

std::array<uint8_t, 5> encode_rel32(uint8_t opcode, uintptr_t from, uintptr_t to) {
    // 32-bit wrap-around arithmetic: a negative (backward) offset comes out as the two's-complement value
    // that rel32 expects, and the host is a 32-bit process so every address fits.
    const uint32_t rel = uint32_t(to) - uint32_t(from + 5);
    std::array<uint8_t, 5> out{opcode};
    std::memcpy(out.data() + 1, &rel, 4);  // x86 is little-endian, like the host
    return out;
}

void write_with_nops(uint8_t* site, std::span<const uint8_t> code, size_t total_len) {
    std::memcpy(site, code.data(), code.size());
    std::memset(site + code.size(), kOpNop, total_len - code.size());
}

}  // namespace host::patch
