// Decimal digits (digits.h): 0x001087D0.
#include "digits/digits.h"

#include "game/kernel.h"

namespace game::digits {

// REP STOSD fills the dwords (skipped for a count of 0: TEST ESI,ESI; JBE). For a value of 0 the last dword gets 0.
// Otherwise ESI walks back from the last dword: DIV by 10, DEC ECX, store the remainder; it stops when ECX reaches 0
// (JBE, unsigned) or the quotient is 0. EAX is the fill on every path that runs.
uint32_t write_digits(uint32_t value, uint32_t count, uint32_t* digits, uint32_t fill) {
    if (count == 0)
        unreachable("0x001087D0 with a count of 0, which writes before the dwords: its 41 callers push 2, 3, 4, 7 or 8");
    for (uint32_t i = 0; i < count; ++i) digits[i] = fill;
    if (value == 0) {
        digits[count - 1] = 0;
        return fill;
    }
    uint32_t remaining = count;
    do {
        --remaining;
        digits[remaining] = value % 10;
        value /= 10;
    } while (remaining != 0 && value != 0);
    return fill;
}

}  // namespace game::digits
