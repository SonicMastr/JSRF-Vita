// The math library's scalar functions (spec M10 §4, Task 5): conversions, clamps, min and max, square roots and
// interpolation. Comparisons keep the original's outcome for NaN (spec M10-D4), and conversions use x86's results
// (M10-D3).
#include <cmath>
#include <cstdint>
#include <cstring>

#include "game/convert.h"
#include "game/float4.h"
#include "game/global.h"
#include "math/math.h"
#include "split/split.h"

namespace game::math {
namespace {

constexpr xmem::GuestAddr kIntegerScale = 0x001E0EC4;   // the float 0x0014CCD0 multiplies by

// The result dword (the split worker's own copy on it, spec M25-D1).
float return_result(float value) {
    split::module_store(kResult, value);
    return value;
}

}  // namespace

// CVTSS2SI of the argument (0x0014C690) and CVTTSS2SI (0x0014C6A0).
int32_t round_float(float f) {
    return round_to_int32(f);
}
int32_t truncate_float(float f) {
    return truncate_to_int32(f);
}

// FLD; FABS: the sign bit cleared (a NaN keeps its payload).
float absolute(float f) {
    return std::fabs(f);
}

float square_root(float f) {
    return return_result(std::sqrt(f));
}

// 0x00186A90 (21 bytes): RCPSS XMM0,[ESP+4]; MOVSS [0x00264BB4],XMM0; FLD [0x00264BB4]; RET. Its callers are the render
// library's 0x00152E90, 0x001533D0 and 0x00153520. Decompiled for spec M19-D4: it was the one function that stored the
// result dword and read it back, so with it returned directly, no thread reads the dword and the two threads' stores to
// it cannot change a result.
float reciprocal(float f) {
    return return_result(reciprocal_estimate(f));
}

// MOV EAX,EDX; CMP ECX,EDX; CMOVG EAX,ECX: the signed larger.
int32_t max_int(int32_t a, int32_t b) {
    return a > b ? a : b;
}

namespace {

// `a` when `take_a`, else `b`, chosen through the bits. FCMOV picks on the comparison's flags, so on a tie of signed
// zeros (+0 and -0 compare equal) the original keeps the operand its flag names. MSVC x86 folds the plain ternaries
// below into MINSS and MAXSS with their operands reordered, even under /fp:strict, and those take the other operand on
// that tie: min_float(+0, -0) came out -0 (M18 T6.1's unit tests, tests/game/test_math_scalar.cpp). A selection of
// bits is not a float select, so no compiler turns it into one.
// The original loads both operands with FLD dword, which quiets a signalling NaN as it loads it (sets the mantissa's top
// bit; Intel SDM, FLD, #IA masked), so what it leaves in ST0 is never one. A float returned in XMM0 or S0 (x64, ARM)
// keeps whatever bits it holds, so a selected NaN is quieted here (MSVC x86 returns through FLD and quiets it anyway).
//
// Spec M22-R8: every compiler but MSVC selects the float itself (a compare and a conditional move on the Cortex-A9, where
// the bit selection below is a dozen integer operations); the ternary is exact there, a tie of signed zeros included,
// because it names the operand and no compiler may swap them (GCC and Clang fold it into MINSS or MAXSS only in the
// operand order that keeps the tie's result). A NaN is quieted on its own branch. The unit tests of both selections run
// on every host (tests/game/test_math_scalar.cpp, the tie and NaN cases).
float select_float(bool take_a, float a, float b) {
#if !defined(_MSC_VER)
    float result = take_a ? a : b;
    if (result != result) {   // a NaN: the original's FLD quieted it
        uint32_t bits;
        std::memcpy(&bits, &result, 4);
        bits |= 0x00400000u;
        std::memcpy(&result, &bits, 4);
    }
    return result;
#else
    uint32_t a_bits, b_bits;
    std::memcpy(&a_bits, &a, 4);
    std::memcpy(&b_bits, &b, 4);
    const uint32_t mask = 0u - uint32_t(take_a);
    uint32_t bits = (a_bits & mask) | (b_bits & ~mask);
    const bool nan = (bits & 0x7F800000u) == 0x7F800000u && (bits & 0x007FFFFFu) != 0;   // all-ones exponent, mantissa
    if (nan) bits |= 0x00400000u;                                                         // the quiet bit
    float result;
    std::memcpy(&result, &bits, 4);
    return result;
#endif
}

}  // namespace

// FLD a; FLD b; FCOM ST(1); FNSTSW; TEST AH,1 (C0: b < a, or unordered); then FCMOVNE (0x0014C850) takes a when C0 is
// set, and FCMOVE (0x0014C870) takes a when it is clear. So the first is the larger, or a when either is NaN; the
// second the smaller, or b when either is NaN. On a tie the first takes b and the second a.
float max_float(float a, float b) {
    return select_float(!(b >= a), a, b);
}
float min_float(float a, float b) {
    return select_float(b >= a, a, b);
}

// FLD b; FSUB a; FMUL t; FADD a: (b - a) * t + a at the x87's 53-bit precision, returned unrounded (spec M10-D6).
double lerp_scalar(float a, float b, float t) {
    return (double(b) - double(a)) * double(t) + double(a);
}

// Interpolates two 0x00RRGGBB colours channel by channel (0x0014CBD0): each channel is masked in place (not shifted),
// the difference converted to float (exact: under 2^24), times t, rounded back (CVTSS2SI), added to `from`'s masked
// channel and masked again. The additions wrap as 32-bit integers, as the original's ADD does.
uint32_t lerp_color(uint32_t from, uint32_t to, float t) {
    const uint32_t masks[3] = {0x00FF0000u, 0x0000FF00u, 0x000000FFu};
    uint32_t result = 0;
    for (uint32_t mask : masks) {
        const int32_t difference = int32_t(to & mask) - int32_t(from & mask);
        const int32_t step = round_to_int32(float(difference) * t);
        result |= ((from & mask) + uint32_t(step)) & mask;
    }
    return result;
}

// CMP EAX,ECX; CMOVG EAX,ECX (the high limit, ECX), then CMP EAX,EDX; CMOVL EAX,EDX (the low limit, EDX): signed.
int32_t clamp_int(int32_t high, int32_t low, int32_t value) {
    if (value > high) value = high;
    if (value < low) value = low;
    return value;
}

// The same with CMOVA and CMOVB: unsigned.
uint32_t clamp_uint(uint32_t high, uint32_t low, uint32_t value) {
    if (value > high) value = high;
    if (value < low) value = low;
    return value;
}

// MAXSS with low, then MINSS with high: MAXSS keeps its destination only when it is greater, MINSS only when it is
// less, so a NaN anywhere gives the later operand.
float clamp_float(float value, float low, float high) {
    float r = value > low ? value : low;
    r = r < high ? r : high;
    return return_result(r);
}

// The argument times the float at 0x001E0EC4 (MULSS), then CVTSS2SI.
int32_t scale_to_int(float f) {
    return round_to_int32(f * global<float>(kIntegerScale));
}

// SQRTSS of x*x + y*y.
float hypotenuse(float x, float y) {
    return return_result(std::sqrt(x * x + y * y));
}

}  // namespace game::math
