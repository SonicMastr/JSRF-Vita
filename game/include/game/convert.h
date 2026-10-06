#pragma once
// Conversions to integers with x86's results (spec M10-D3, M11-D6). The original converts with CVTSS2SI and FISTP, which round
// to nearest with ties to even (the game never changes the rounding mode: no FLDCW in game code, no LDMXCSR anywhere),
// and with CVTTSS2SI, which truncates toward zero. All three give 0x80000000, x86's "integer indefinite", when the
// result does not fit in an int32 or the value is NaN. A C++ cast is undefined there, and ARM would saturate, so every
// conversion in the game code goes through these.
#include <cmath>
#include <cstdint>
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

}  // namespace detail

// CVTSS2SI / FISTP: to the nearest integer, ties to even. std::nearbyint rounds in the current mode, which the program
// leaves at its default, round-to-nearest-even.
inline int32_t round_to_int32(double value) {
    const double rounded = std::nearbyint(value);
    return detail::fits_int32(rounded) ? int32_t(rounded) : detail::kIntegerIndefinite;
}

// CVTTSS2SI: toward zero.
inline int32_t truncate_to_int32(double value) {
    const double truncated = std::trunc(value);
    return detail::fits_int32(truncated) ? int32_t(truncated) : detail::kIntegerIndefinite;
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
