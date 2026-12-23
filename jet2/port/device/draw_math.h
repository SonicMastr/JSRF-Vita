// Small arithmetic of a draw's set-up in host/device.cpp that libm made a call of.
#pragma once

#include <stdint.h>

namespace jet2::device {

// (int32_t)ceilf(x) without the call: the Cortex-A9 has no rounding instruction, so ceilf is a libm function, and
// Prepare asked it twice a draw for the scissor (CPU capture g1, finding C6). Truncation towards zero, plus one when
// that cut a fraction from a positive value. Equal to the cast of ceilf for every x whose ceiling is an int32_t; a
// NaN gives 0 on ARM in both forms, and past the range the ARM conversion saturates and the guard keeps the sum from
// wrapping, as the cast of ceilf saturates.
inline int32_t ceil_to_int(float x) {
    const int32_t whole = int32_t(x);
    return whole + int32_t(x > float(whole) && whole != INT32_MAX);
}

}  // namespace jet2::device
