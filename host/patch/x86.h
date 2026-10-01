#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace host::patch {

constexpr uint8_t kOpCallRel32 = 0xE8;
constexpr uint8_t kOpJmpRel32 = 0xE9;
constexpr uint8_t kOpNop = 0x90;

// `opcode rel32` placed at `from`, transferring to `to`.
std::array<uint8_t, 5> encode_rel32(uint8_t opcode, uintptr_t from, uintptr_t to);

// Copies `code` to `site` and fills the rest of [site, site + total_len) with NOPs.
void write_with_nops(uint8_t* site, std::span<const uint8_t> code, size_t total_len);

}  // namespace host::patch
