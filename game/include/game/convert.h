#pragma once
// Conversions to integers with x86's results (spec M10-D3, M11-D6). The original converts with CVTSS2SI and FISTP, which round
// to nearest with ties to even (the game never changes the rounding mode: no FLDCW in game code, no LDMXCSR anywhere),
// and with CVTTSS2SI, which truncates toward zero. All three give 0x80000000, x86's "integer indefinite", when the
// result does not fit in an int32 or the value is NaN. A C++ cast is undefined there, and ARM would saturate, so every
// conversion in the game code goes through these.
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>

namespace game {

namespace detail {

constexpr int32_t kIntegerIndefinite = std::numeric_limits<int32_t>::min();

// Whether an integral double fits in an int32. False for NaN (every comparison with NaN is false).
inline bool fits_int32(double integral) {
    return integral >= -2147483648.0 && integral <= 2147483647.0;
}

// The same for int64: [-2^63, 2^63). 2^63 - 1 is not a double, so the upper bound is exclusive.
inline bool fits_int64(double integral) {
    return integral >= -9223372036854775808.0 && integral < 9223372036854775808.0;
}

// std::nearbyint and std::trunc are library routines on the Cortex-A9 (VFPv3 has no round-to-integral instruction): in
// the Razor capture of the Dogenzaka stage (M18) `rint` alone was 0.4% of the game's samples, from the translation's
// CVTSS2SI. round_half_even gives std::nearbyint's result without the call. Every double of magnitude 2^52 or more is
// an integer, so for a smaller one adding 2^52 (subtracting, for a negative one) leaves no fraction bits: the addition
// itself rounds to the nearest integer, ties to even, and taking 2^52 back is exact. That needs round-to-nearest (the
// game never changes it; M15-D13 clears the Vita's FPSCR RMode for every guest thread) and each operation rounded to
// double: the build forbids FMA contraction and fast-math, and a compiler that keeps excess precision (x87 code, where
// __FLT_EVAL_METHOD__ is not 0) uses std::nearbyint. The result's sign of zero can differ from std::nearbyint's
// (-0.25 gives +0.0); the conversions below only take its integer value.
constexpr double kTwoTo52 = 4503599627370496.0;
inline double round_half_even(double value) {
#if defined(__FLT_EVAL_METHOD__) && __FLT_EVAL_METHOD__ != 0
    return std::nearbyint(value);
#else
    if (!(std::fabs(value) < kTwoTo52)) return value;   // already integral, or infinite, or NaN
    return value >= 0.0 ? (value + kTwoTo52) - kTwoTo52 : (value - kTwoTo52) + kTwoTo52;
#endif
}

}  // namespace detail

// CVTSS2SI / FISTP: to the nearest integer, ties to even (detail::round_half_even, std::nearbyint's result in the
// default rounding mode, which the program never changes).
inline int32_t round_to_int32(double value) {
    const double rounded = detail::round_half_even(value);
    return detail::fits_int32(rounded) ? int32_t(rounded) : detail::kIntegerIndefinite;
}

// Spec M22-R8: the same conversion of a float, without the double arithmetic (round_float, 0x0014C690, is a CVTSS2SI of
// a float and the census's 0.39 ms a frame on the game thread). For |value| < 2^22, value + 1.5 * 2^23 lies in
// [2^23, 2^24), where a float's spacing is exactly 1, so the addition itself rounds to the nearest integer with ties to
// even (the rounding mode the program never changes, M15-D13) and the sum's mantissa field holds that integer plus the
// bias: the integer is the sum's bits minus 1.5 * 2^23's (0x4B400000). A value of 2^22 or more, a NaN or an infinity
// takes the double path above (tests/game/test_convert.cpp compares every 1,009th float pattern and the boundaries
// with it). A compiler that keeps excess precision (x87 code) uses the double path throughout.
inline int32_t round_to_int32(float value) {
#if defined(__FLT_EVAL_METHOD__) && __FLT_EVAL_METHOD__ != 0
    return round_to_int32(static_cast<double>(value));
#else
    if (std::fabs(value) < 4194304.0f) {
        const float biased = value + 12582912.0f;
        uint32_t bits;
        std::memcpy(&bits, &biased, sizeof bits);
        return static_cast<int32_t>(bits - 0x4B400000u);
    }
    return round_to_int32(static_cast<double>(value));
#endif
}

// CVTTSS2SI: toward zero. The cast truncates toward zero and is defined exactly when the truncation fits in an int32,
// which is when the value lies strictly between -2^31 - 1 and 2^31 (no std::trunc call; NaN fails both comparisons).
inline int32_t truncate_to_int32(double value) {
    return value > -2147483649.0 && value < 2147483648.0 ? int32_t(value) : detail::kIntegerIndefinite;
}

// The same for a float, compared as a float (the float nearest below 2^31 is 2147483520, and no float lies strictly
// between -2^31 - 1 and -2^31, so the double version's bounds are the float bounds -2^31 and 2^31).
inline int32_t truncate_to_int32(float value) {
    return value >= -2147483648.0f && value < 2147483648.0f ? int32_t(value) : detail::kIntegerIndefinite;
}

// The CRT's _ftol (0x0017C3E8; spec M11-D6), which the original calls with a value in ST0 and reads from EDX:EAX: toward
// zero. It rounds with FISTP, then steps one toward zero when that rounding went away from zero, so its result is the
// truncation; FISTP's 0x8000000000000000 passes through unchanged for NaN, infinities and values outside int64. A caller
// that reads only EAX takes the low dword, uint32_t(truncate_to_int64(x)): outside int32 that is not
// truncate_to_int32's 0x80000000 (4294967296.75 gives 0).
inline int64_t truncate_to_int64(double value) {
    const double truncated = std::trunc(value);
    return detail::fits_int64(truncated) ? int64_t(truncated) : std::numeric_limits<int64_t>::min();
}

}  // namespace game
