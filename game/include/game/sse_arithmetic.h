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

// The rule for a NaN result, out of line and cold (spec M22-D4): the ordinary result is the common one by far, and with
// the rule inlined at every one of the translation's SSE operations GCC -Os kept a call to the whole function at most of
// them (`game::detail::sse_arithmetic_result` was 0.25 ms of the heavy window's game thread on its own, M22-D1).
#if defined(__GNUC__)
#define JSRF_SSE_NAN_COLD __attribute__((noinline, cold))
#define JSRF_SSE_ALWAYS_INLINE __attribute__((always_inline)) inline
#define JSRF_SSE_LIKELY(condition) __builtin_expect(!!(condition), 1)
#elif defined(_MSC_VER)
#define JSRF_SSE_NAN_COLD __declspec(noinline)
#define JSRF_SSE_ALWAYS_INLINE __forceinline
#define JSRF_SSE_LIKELY(condition) (condition)
#else
#define JSRF_SSE_NAN_COLD
#define JSRF_SSE_ALWAYS_INLINE inline
#define JSRF_SSE_LIKELY(condition) (condition)
#endif

JSRF_SSE_NAN_COLD inline float sse_nan_result(float first, float second) {
    // Intel SDM vol. 1, sections 4.8.3.7 and 11.5.2: the destination NaN takes
    // priority, then the source NaN; a newly invalid operation returns FP indefinite.
    // ARM VFP produces positive default NaN, even with FPSCR.DN clear (M15 device note).
    const uint32_t a = float_bits(first), b = float_bits(second);
    if (float_is_nan_bits(a)) return float_from_bits(a | 0x00400000u);
    if (float_is_nan_bits(b)) return float_from_bits(b | 0x00400000u);
    return float_from_bits(0xFFC00000u);
}

JSRF_SSE_ALWAYS_INLINE float sse_arithmetic_result(float result, float first, float second) {
    if (JSRF_SSE_LIKELY(!float_is_nan_bits(float_bits(result)))) return result;
    return sse_nan_result(first, second);
}

// The hardware's `first op second`, its NaN chosen by SSE's rule on every host. The PC once kept the hardware result
// unclassified, but a compiler may swap a commutative ADDSS or MULSS's operands, and then the other NaN comes out: the
// x86 hybrid's translation of 0x001BAC00 did so at dogenzaka_stage.txt's frame 11,459, unlike the original and the x64
// build (notes/2026-10-18-recomp-table-coverage.md, "The stage route"). An ordinary result costs one integer test.
JSRF_SSE_ALWAYS_INLINE float host_sse_result(float result, float first, float second) {
    return sse_arithmetic_result(result, first, second);
}
}  // namespace detail

JSRF_SSE_ALWAYS_INLINE float sse_add(float a, float b) {
    return detail::host_sse_result(a + b, a, b);
}
JSRF_SSE_ALWAYS_INLINE float sse_subtract(float a, float b) {
    return detail::host_sse_result(a - b, a, b);
}
JSRF_SSE_ALWAYS_INLINE float sse_multiply(float a, float b) {
    return detail::host_sse_result(a * b, a, b);
}
inline float sse_divide(float a, float b) {
    return detail::host_sse_result(a / b, a, b);
}
inline float sse_sqrt(float a) {
    return detail::host_sse_result(std::sqrt(a), a, a);
}
}  // namespace game
