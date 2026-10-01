#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace host::patch {

// x86 opcodes: CALL rel32 and JMP rel32 are each 1 opcode byte + a 4-byte signed offset (5 bytes total);
// NOP is the one-byte no-op used to pad the rest of a replaced instruction.
constexpr uint8_t kOpCallRel32 = 0xE8;
constexpr uint8_t kOpJmpRel32 = 0xE9;
constexpr uint8_t kOpNop = 0x90;

// `opcode rel32` placed at `from`, transferring to `to`. The offset is relative to the end of the
// instruction (from + 5), not to its start.
std::array<uint8_t, 5> encode_rel32(uint8_t opcode, uintptr_t from, uintptr_t to);

// Copies `code` to `site` and fills the rest of [site, site + total_len) with NOPs. Used when a 5-byte
// CALL/JMP replaces a longer instruction: the leftover bytes must not be left as the tail of the old
// instruction, which the CPU would decode as garbage.
void write_with_nops(uint8_t* site, std::span<const uint8_t> code, size_t total_len);

}  // namespace host::patch
