#pragma once
// x87 behaviours the model area's decompiled code reproduces (the CRT's _controlfp(_PC_53), 0x0017DB1E, keeps the x87 at
// 53-bit precision: a value kept on its stack is a double here, and a dword stored from it is a float).
#include <cstdint>
#include <cstring>

#include "game/convert.h"

namespace game::model {

// FLD m32 turns a signaling NaN into a quiet one (it sets the top mantissa bit), and the FSTP m32 that follows stores that;
// every other float round-trips unchanged.
inline float through_the_x87(float value) {
    uint32_t bits;
    std::memcpy(&bits, &value, 4);
    if ((bits & 0x7F800000u) == 0x7F800000u && (bits & 0x007FFFFFu) != 0) bits |= 0x00400000u;
    std::memcpy(&value, &bits, 4);
    return value;
}

// CALL _ftol (0x0017C3E8) and a read of EAX alone: the low dword of the truncation toward zero.
inline int32_t ftol_eax(double value) {
    return int32_t(uint32_t(truncate_to_int64(value)));
}

// SUB of two dwords, which wraps.
inline int32_t wrapping_difference(int32_t later, int32_t earlier) {
    return int32_t(uint32_t(later) - uint32_t(earlier));
}

}  // namespace game::model
