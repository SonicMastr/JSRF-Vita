#pragma once
// Helpers the progress object's files share (game/src/progress/).
#include <xmem/guest.h>

#include <cstdint>

#include "progress/progress.h"

namespace game::progress::detail {

// The value at byte `offset` from the object, the address computed in 32 bits as the original's addressing modes
// compute it. Methods that do not check an index (a stage number from a table, a slot, a spot-map row) reach past the
// field the index names; this follows them exactly where a C++ array index would be undefined.
template <typename T>
T& at(Progress* self, uint32_t offset) {
    return *xmem::host<T>(xmem::guest(self) + offset);
}

// The bit a SHL of 1 by `bit` sets: x86 takes the count modulo 32 (MOV reg,1; SHL reg,CL).
inline uint32_t bit_mask(uint32_t bit) {
    return 1u << (bit & 31);
}

// Bit `bit` of the bit set at `offset`: the dword (bit >> 5) and the mask (bit & 31), as every set method computes it.
inline uint32_t& set_word(Progress* self, uint32_t offset, uint32_t bit) {
    return at<uint32_t>(self, offset + (bit >> 5) * 4);
}

// The number of set bits in `words` dwords from `words`: 0x00039FD0 and 0x0003A5C0 test each bit in turn.
uint32_t count_bits(const uint32_t* words, uint32_t count);

// Copies `count` dwords upwards, one at a time, as REP MOVSD does (the copies here never overlap).
void copy_dwords(void* to, const void* from, uint32_t count);

}  // namespace game::progress::detail
