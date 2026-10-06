#pragma once
// Decimal digits for the game's number displays: 0x001087D0 splits a number into one dword per digit. It has no class;
// its 41 callers are the progress code (0x0003CE10) and the interface code at 0x000F8890-0x00110890, each with a
// fixed count of 2, 3, 4, 7 or 8 digits.
#include <cstdint>

namespace game::digits {

// 0x001087D0, cdecl: fills `digits[0..count)` with `fill`, then writes `value`'s decimal digits from the last dword
// back, the least significant last, until the value runs out or the dwords do (so the leading dwords keep `fill`, and a
// value with more digits keeps only its last `count`). A value of 0 writes one 0 digit. Returns `fill`, which REP STOSD
// leaves in EAX.
uint32_t write_digits(uint32_t value, uint32_t count, uint32_t* digits, uint32_t fill);

}  // namespace game::digits
