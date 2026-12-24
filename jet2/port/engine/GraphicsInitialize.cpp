// MUSASHI/GraphicsInitialize.cpp's assembly function (0x00154C10) in C++.
#include "engine.h"

#include "MUSASHI/GraphicsInitialize.hpp"

JET2_ENGINE_BEGIN

// 0x00154C10. CVTSS2SI: the value rounded to an integer in the current rounding mode (to nearest even by default).
// NaN and values outside the int range give 0x80000000, x86's "integer indefinite"; ARM would saturate, so that case
// is written out.
int ROUND(float value) {
    if (!(value >= -2147483648.0f && value < 2147483648.0f)) return (int)0x80000000u;
    return engine::round_to_int32_in_range(value);
}

JET2_ENGINE_END
