// Helpers the progress object's files share (detail.h), and the stage-id lookup every stage method starts with.
#include "progress/detail.h"

#include "game/global.h"

namespace game::progress {

// MOV EAX,id; SHR EAX,16; DIV 10 (the remainder q); MOVZX of the low word; DIV 10 (the remainder r); then
// LEA ESI,[q+q*4]; LEA EDX,[r+ESI*2]: index r + 10q into the dword table 0x001EFC88. Both divisions are unsigned. The
// table has 60 entries; an index of 60-99 reads the next tables' dwords, as the original would.
uint32_t stage_number(uint32_t stage_id) {
    const uint32_t major = (stage_id >> 16) % 10;
    const uint32_t minor = (stage_id & 0xFFFF) % 10;
    return global<uint32_t>(kStageNumbers + (minor + major * 10) * 4);
}

namespace detail {

uint32_t count_bits(const uint32_t* words, uint32_t count) {
    uint32_t total = 0;
    for (uint32_t i = 0; i < count; ++i)
        for (uint32_t bit = 0; bit < 32; ++bit) total += (words[i] >> bit) & 1;
    return total;
}

void copy_dwords(void* to, const void* from, uint32_t count) {
    uint8_t* d = static_cast<uint8_t*>(to);
    const uint8_t* s = static_cast<const uint8_t*>(from);
    for (uint32_t i = 0; i < count * 4; ++i) d[i] = s[i];
}

}  // namespace detail
}  // namespace game::progress
