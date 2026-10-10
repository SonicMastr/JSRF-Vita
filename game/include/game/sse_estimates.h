#pragma once
#include <cstdint>

namespace game::detail {
// M15-D12: the build captures the reference CPU's SSE estimates. A normal input uses its high 12 mantissa bits;
// rsqrt also uses the exponent's parity. Each table stores the output mantissa without its 11 trailing zero bits.
// The capture tool verifies every mantissa and every exponent/bin edge against hardware before writing a profile.
inline uint32_t sse_reciprocal_bits(uint32_t input, const uint16_t* table) {
    const uint32_t sign = input & 0x80000000u;
    const uint32_t exponent = (input >> 23) & 255u;
    const uint32_t mantissa = input & 0x007fffffu;
    // Intel SDM RCPSS: subnormal inputs are signed zero, NaNs are quieted, subnormal results are flushed.
    if (exponent == 0) return sign | 0x7f800000u;
    if (exponent == 255) return mantissa ? input | 0x00400000u : sign;
    if (exponent >= 253) return sign;
    // Captured reciprocal mantissas lie below 1: subtract the input exponent from 2*bias - 1 (M15-D12).
    return sign | ((253u - exponent) << 23) | (uint32_t(table[mantissa >> 11]) << 11);
}

inline uint32_t sse_rsqrt_bits(uint32_t input, const uint16_t* table) {
    const uint32_t exponent = (input >> 23) & 255u;
    const uint32_t mantissa = input & 0x007fffffu;
    // Intel SDM RSQRTSS: signed zero/subnormal -> signed infinity; negative nonzero -> indefinite quiet NaN.
    if (exponent == 0) return (input & 0x80000000u) | 0x7f800000u;
    if (exponent == 255 && mantissa) return input | 0x00400000u;
    if (input & 0x80000000u) return 0xffc00000u;
    if (exponent == 255) return 0;
    const uint32_t index = ((exponent & 1u) << 12) | (mantissa >> 11);
    // The two parity tables lie below 1; biased reciprocal-root exponent is floor((3*bias - 1 - E)/2).
    return (((380u - exponent) / 2u) << 23) | (uint32_t(table[index]) << 11);
}
}  // namespace game::detail
