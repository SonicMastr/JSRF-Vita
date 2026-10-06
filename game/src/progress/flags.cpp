// The progress object's event flags (0x00039B50-0x00039DE0, 0x0003AE20) and status bits (0x00039CF0, 0x00039D10).
//
// A flag id packs three fields, which 0x00039B50 and 0x00039BE0 unpack the same way:
//   bits 0-2   the kind: 0 is flag_set_0 (+0x6A14, outside the save block), 1-3 are flag_sets (+0x18, +0x58, +0x98);
//              CMP kind,3; JA (or CMP 4; JAE) returns before the jump table, so kinds 4-7 select nothing
//   bits 3-18  the index (SHR 3; AND 0xFFFF): a bit of the 512-bit set, below 0x200 (CMP 0x200; JAE)
//   bit 19     the value (SHR 0x13; AND 1): what the bit is compared with, or set to
// The jump tables 0x00039BC8 and 0x00039C5C also have a fifth case that reads a set's address from the stack; the
// kind checks above make it unreachable, so it is not written here.
#include "game/kernel.h"
#include "progress/detail.h"
#include "progress/progress.h"

namespace game::progress {
namespace {

constexpr uint32_t kFlagIndices = 0x200;

uint32_t kind_of(uint32_t id) {
    return id & 7;
}
uint32_t index_of(uint32_t id) {
    return (id >> 3) & 0xFFFF;
}
uint32_t value_of(uint32_t id) {
    return (id >> 19) & 1;
}

// The set of kind 0-3: LEA of +0x6A14, +0x18, +0x58 or +0x98.
uint32_t* flag_set(Progress* self, uint32_t kind) {
    return kind == 0 ? self->flag_set_0 : self->flag_sets[kind - 1];
}

}  // namespace

// SUB EAX,EDI; NEG EAX; SBB EAX,EAX; INC EAX: 1 when the bit equals the value, else 0.
uint32_t flag_matches(Progress* self, uint32_t id) {
    const uint32_t kind = kind_of(id), index = index_of(id);
    if (kind > 3 || index >= kFlagIndices) return 0;
    const uint32_t bit = (flag_set(self, kind)[index >> 5] >> (index & 31)) & 1;
    return bit == value_of(id) ? 1 : 0;
}

// The original stores the word with the bit cleared, then (for a value of 1) again with it set.
void write_flag(Progress* self, uint32_t id) {
    const uint32_t kind = kind_of(id), index = index_of(id);
    if (kind > 3 || index >= kFlagIndices) return;
    uint32_t& word = flag_set(self, kind)[index >> 5];
    const uint32_t mask = detail::bit_mask(index);
    word &= ~mask;
    if (value_of(id) != 0) word |= mask;
}

// Stops at the first id that does not match (TEST EAX,EAX; JE to the 0 return).
uint32_t flags_all_match(Progress* self, const uint32_t* ids, uint32_t count) {
    for (uint32_t i = 0; i < count; ++i) {
        if (flag_matches(self, ids[i]) == 0) return 0;
    }
    return 1;
}

void write_flags(Progress* self, const uint32_t* ids, uint32_t count) {
    for (uint32_t i = 0; i < count; ++i) write_flag(self, ids[i]);
}

// AND index,0xFFFF; OR 0x10000; SHL 3; OR kind & 7: the id of (kind, index) with the value 1.
uint32_t flag_is_set(Progress* self, uint32_t kind, uint32_t index) {
    return flag_matches(self, (((index & 0xFFFF) | 0x10000) << 3) | (kind & 7));
}

// The value's bit 0 becomes the id's bit 19 (AND 1; SHL 0x10, then SHL 3 with the index).
void set_flag(Progress* self, uint32_t kind, uint32_t index, uint32_t value) {
    write_flag(self, ((((value & 1) << 16) | (index & 0xFFFF)) << 3) | (kind & 7));
}

// REP STOSD of 0x10 zero dwords over the kind's set. Above 3 (JA past the jump table 0x0003AE88) the original zeroes
// 0x40 bytes at an address it reads from the caller's stack; its two callers pass 0 and 1 (0x0004AB7F, 0x00053B54).
void clear_flag_set(Progress* self, uint32_t kind) {
    if (kind > 3) unreachable("0x0003AE20: a flag kind above 3 (its callers 0x0004A910 and 0x00053B40 pass 0 and 1)");
    uint32_t* set = flag_set(self, kind);
    for (uint32_t i = 0; i < 16; ++i) set[i] = 0;
}

// CMP ECX,0x20; JAE: bits 32 and above are refused before the shift.
void clear_status_bit(Progress* self, uint32_t bit) {
    if (bit >= 32) return;
    self->status_bits &= ~(1u << bit);
}

uint32_t status_bit(Progress* self, uint32_t bit) {
    if (bit >= 32) return 0;
    return (self->status_bits & (1u << bit)) != 0 ? 1 : 0;
}

}  // namespace game::progress
