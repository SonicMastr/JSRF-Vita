#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>

namespace game {
namespace detail {
inline uint32_t float_bits(float value) {
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
}
inline float float_from_bits(uint32_t bits) {
    float value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}
inline bool float_is_nan_bits(uint32_t bits) { return (bits & 0x7FFFFFFFu) > 0x7F800000u; }

inline float sse_arithmetic_result(float result, float first, float second) {
    if (!float_is_nan_bits(float_bits(result))) return result;
    // Intel SDM vol. 1, sections 4.8.3.7 and 11.5.2: the destination NaN takes
    // priority, then the source NaN; a newly invalid operation returns FP indefinite.
    // ARM VFP produces positive default NaN, even with FPSCR.DN clear (M15 device note).
    const uint32_t a = float_bits(first), b = float_bits(second);
    if (float_is_nan_bits(a)) return float_from_bits(a | 0x00400000u);
    if (float_is_nan_bits(b)) return float_from_bits(b | 0x00400000u);
    return float_from_bits(0xFFC00000u);
}
inline float host_sse_result(float result, float first, float second) {
#if defined(_M_IX86) || defined(_M_X64) || defined(__SSE__)
    // Keep the PC's existing hardware arithmetic, without a classification on its hot path.
    (void)first;
    (void)second;
    return result;
#else
    return sse_arithmetic_result(result, first, second);
#endif
}
}  // namespace detail

inline float sse_add(float a, float b) {
    return detail::host_sse_result(a + b, a, b);
}
inline float sse_subtract(float a, float b) {
    return detail::host_sse_result(a - b, a, b);
}
inline float sse_multiply(float a, float b) {
    return detail::host_sse_result(a * b, a, b);
}
inline float sse_divide(float a, float b) {
    return detail::host_sse_result(a / b, a, b);
}
inline float sse_sqrt(float a) {
    return detail::host_sse_result(std::sqrt(a), a, a);
}
}  // namespace game
