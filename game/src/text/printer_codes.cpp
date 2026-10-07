// The text printer's character lookups (game/src/text/text.h): which kind a Shift-JIS code is, and where a character
// is in font 0's or font 1's table. The printer calls them as methods (ECX is the printer), but none reads `this`, so
// they are free functions here.
#include "game/global.h"
#include "text/printer_memory.h"
#include "text/text.h"

namespace game::text {
namespace {

uint16_t kind_bound(uint32_t i) {
    return global<uint16_t>(kKindBounds + 2 * i);
}
int32_t kind_start(uint32_t kind) {
    return global<int32_t>(kKindStarts + 4 * kind);
}
uint16_t double_byte_code(int32_t index) {
    return global<DoubleByteCode>(kDoubleByteCodes + uint32_t(index) * uint32_t(sizeof(DoubleByteCode))).code;
}

}  // namespace

// 0x0003C730 (RET 4): the code's low word (MOV AX,[ESP+4]) against the bounds at 0x001F8B70 with unsigned compares
// (JAE): below the first, -1; then 0 (symbols), 1 (letters and digits), 2 (hiragana), 3 (katakana), and 4 (kanji) at
// or above the fifth (SBB EAX,EAX; ADD EAX,4).
int32_t double_byte_kind(uint32_t code) {
    const uint16_t c = uint16_t(code);
    if (c < kind_bound(0)) return -1;
    if (c < kind_bound(1)) return 0;
    if (c < kind_bound(2)) return 1;
    if (c < kind_bound(3)) return 2;
    if (c < kind_bound(4)) return 3;
    return 4;
}

// 0x0003C790 (RET 8). The table is sorted by kind, kanji first; each kind's part runs from its start (the dwords at
// 0x001F8B80) to the start of the kind after it in the table, so the counts are differences of starts (the jump table
// at 0x0003C81C):
//   kind 0: 0x56E - start[0]   kind 1: start[0] - start[1]   kind 2: start[3] - start[2]   kind 3: start[1] - start[3]
// Any other kind (JA, unsigned) takes its count from the code itself, whole, and its start from the dword after the
// four. The original's callers pass only kinds 0-3. The search compares the code's low word with each entry's, and
// returns start + i, or -1 (EAX was set to -1 on entry).
int32_t find_double_byte(int32_t kind, uint32_t code) {
    int32_t count;
    switch (uint32_t(kind)) {
        case 0: count = int32_t(uint32_t(kDoubleByteCodeCount) - uint32_t(kind_start(0))); break;
        case 1: count = int32_t(uint32_t(kind_start(0)) - uint32_t(kind_start(1))); break;
        case 2: count = int32_t(uint32_t(kind_start(3)) - uint32_t(kind_start(2))); break;
        case 3: count = int32_t(uint32_t(kind_start(1)) - uint32_t(kind_start(3))); break;
        default: count = int32_t(code); break;
    }
    if (count <= 0) return -1;
    const int32_t start = kind_start(uint32_t(kind));
    const uint16_t c = uint16_t(code);
    for (int32_t i = 0; i < count; ++i) {
        const int32_t index = int32_t(uint32_t(start) + uint32_t(i));
        if (double_byte_code(index) == c) return index;
    }
    return -1;
}

// 0x0003C830 (RET 4): the kanji are the table's first entries, as many as kind 2's start (0x001F8B88).
int32_t find_kanji(uint32_t code) {
    const int32_t count = global<int32_t>(kKanjiCount);
    const uint16_t c = uint16_t(code);
    for (int32_t i = 0; i < count; ++i) {
        if (double_byte_code(i) == c) return i;
    }
    return -1;
}

// 0x0003C860 (RET 8): font 1's table searched outward from `start`, up to 0x9C entries each way. At each distance i
// the entry start + i is tried first, while it is below 0x9C (signed: JGE), then start - i, while that is above 0
// (TEST EBX,EBX; JLE), so entry 0 is reached only going forward. The code's low word is compared.
int32_t find_single_byte(int32_t start, uint32_t code) {
    const uint16_t c = uint16_t(code);
    for (int32_t i = 0; i < kSingleByteGlyphCount; ++i) {
        const int32_t ahead = int32_t(uint32_t(start) + uint32_t(i));
        if (ahead < kSingleByteGlyphCount && detail::single_byte_glyph(ahead).code == c) return ahead;
        const int32_t behind = int32_t(uint32_t(start) - uint32_t(i));
        if (behind > 0 && detail::single_byte_glyph(behind).code == c) return behind;
    }
    return -1;
}

}  // namespace game::text
