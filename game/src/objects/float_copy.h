#pragma once
// A float copied through the x87 (FLD dword; FSTP dword) comes out the same except for a signalling NaN, which the load
// quiets (Intel SDM, FLD, #IA masked): the mantissa's top bit is set. Copies the original makes through integer registers
// (MOV) keep the bits; the ones it makes through the x87 take them through here.
#include <cstdint>
#include <cstring>

namespace game::objects {

inline uint32_t after_x87_copy(uint32_t bits) {
    const bool nan = (bits & 0x7F800000u) == 0x7F800000u && (bits & 0x007FFFFFu) != 0;   // all-ones exponent, mantissa
    return nan ? (bits | 0x00400000u) : bits;
}

// Stores `value` into `destination` as FSTP dword does after an FLD of the same float.
inline void store_after_x87_copy(float* destination, float value) {
    uint32_t bits;
    std::memcpy(&bits, &value, 4);
    bits = after_x87_copy(bits);
    std::memcpy(destination, &bits, 4);
}

}  // namespace game::objects
