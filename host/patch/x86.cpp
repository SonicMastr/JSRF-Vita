#include "patch/x86.h"

#include <cstring>

namespace host::patch {

std::array<uint8_t, 5> encode_rel32(uint8_t opcode, uintptr_t from, uintptr_t to) {
    const uint32_t rel = uint32_t(to) - uint32_t(from + 5);
    std::array<uint8_t, 5> out{opcode};
    std::memcpy(out.data() + 1, &rel, 4);
    return out;
}

void write_with_nops(uint8_t* site, std::span<const uint8_t> code, size_t total_len) {
    std::memcpy(site, code.data(), code.size());
    std::memset(site + code.size(), kOpNop, total_len - code.size());
}

}  // namespace host::patch
