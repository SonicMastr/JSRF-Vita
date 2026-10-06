#pragma once
// Conversions to integers with x86's results (spec M10-D3). The original converts with CVTSS2SI and FISTP, which round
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

}  // namespace game
