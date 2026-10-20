// The math library's scalar functions (spec M10 §4, plan Task 5): conversions with x86's results, min and max that
// keep the original's outcome for NaN (M10-D4), the x87's unrounded interpolation (M10-D6) and colour interpolation.
#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>

#include "game/float4.h"
#include "math_fixture.h"

namespace m = game::math;
using test_support::bits_of;
using test_support::MathFixture;

namespace {

const float kNaN = std::numeric_limits<float>::quiet_NaN();

float float_from_bits(uint32_t bits) {
    float f;
    std::memcpy(&f, &bits, 4);
    return f;
}

}  // namespace

TEST_CASE("math: conversions, absolute value and square root") {
    MathFixture f;
    CHECK(m::round_float(2.5f) == 2);
    CHECK(m::round_float(3.5f) == 4);
    CHECK(m::round_float(kNaN) == std::numeric_limits<int32_t>::min());
    CHECK(m::truncate_float(-1.7f) == -1);
    CHECK(bits_of(m::absolute(-0.0f)) == 0u);
    CHECK(m::absolute(-3.25f) == 3.25f);
    CHECK(m::square_root(16.0f) == 4.0f);
    CHECK(f.result() == 4.0f);
    // 0x00186A90: RCPSS of the argument, through the estimate seam (spec M10-D1), stored in the result dword and
    // returned (spec M19-D4: returned directly, so no thread reads the dword back).
    const float estimate = game::reciprocal_estimate(4.0f);
    CHECK(bits_of(m::reciprocal(4.0f)) == bits_of(estimate));
    CHECK(bits_of(f.result()) == bits_of(estimate));
    CHECK(std::fabs(estimate - 0.25f) <= 0.25f * 1.5f / 4096.0f);   // RCPSS: relative error at most 1.5 * 2^-12
    CHECK(m::hypotenuse(3.0f, 4.0f) == 5.0f);
    CHECK(f.result() == 5.0f);
    f.at<float>(0x001E0EC4) = 255.0f;   // the scale 0x0014CCD0 reads
    CHECK(m::scale_to_int(0.5f) == 128);    // 127.5: ties to even
    CHECK(m::scale_to_int(0.25f) == 64);    // 63.75
}

TEST_CASE("math: max and min, with the x87's outcome when an operand is NaN") {
    CHECK(m::max_int(-3, 2) == 2);
    CHECK(m::max_int(7, 2) == 7);
    CHECK(m::max_float(1, 2) == 2);
    CHECK(m::max_float(2, 1) == 2);
    CHECK(std::isnan(m::max_float(kNaN, 1)));   // unordered sets C0: the first operand
    CHECK(m::max_float(1, kNaN) == 1);
    CHECK(m::min_float(1, 2) == 1);
    CHECK(m::min_float(2, 1) == 1);
    CHECK(m::min_float(kNaN, 1) == 1);           // unordered: the second operand
    CHECK(std::isnan(m::min_float(1, kNaN)));
    // A tie of signed zeros: FCMOVNE leaves b (the larger takes the second operand on a tie), FCMOVE takes a.
    CHECK(bits_of(m::max_float(0.0f, -0.0f)) == 0x80000000u);
    CHECK(bits_of(m::max_float(-0.0f, 0.0f)) == 0u);
    CHECK(bits_of(m::min_float(0.0f, -0.0f)) == 0u);
    CHECK(bits_of(m::min_float(-0.0f, 0.0f)) == 0x80000000u);
}

TEST_CASE("math: max and min return a selected signalling NaN quieted, as the original's FLD leaves it") {
    // 0x0014C850 and 0x0014C870 load both operands with FLD dword, which quiets a signalling NaN as it loads it (sets
    // the mantissa's top bit, 0x00400000; Intel SDM, FLD, #IA masked) before FCMOV selects, and the caller stores the
    // selection from ST0 (0x00017D2C's FSTP). A float returned in XMM0 or S0 (x64, ARM) would keep the signalling bits.
    const float snan = float_from_bits(0x7F800001u);
    CHECK(bits_of(m::max_float(snan, 1.0f)) == 0x7FC00001u);   // unordered: the larger takes a
    CHECK(bits_of(m::min_float(1.0f, snan)) == 0x7FC00001u);   // unordered: the smaller takes b
    CHECK(bits_of(m::max_float(1.0f, snan)) == bits_of(1.0f));  // the operand selected is not a NaN
    CHECK(bits_of(m::min_float(snan, 1.0f)) == bits_of(1.0f));
    CHECK(bits_of(m::max_float(float_from_bits(0xFF812345u), 0.0f)) == 0xFFC12345u);   // sign and payload kept
    CHECK(bits_of(m::min_float(0.0f, float_from_bits(0x7FC00005u))) == 0x7FC00005u);   // a quiet NaN as it is
}

TEST_CASE("math: lerp_scalar is computed and returned at the x87's 53 bits, not rounded to float") {
    CHECK(m::lerp_scalar(1, 3, 0.25f) == 1.5);
    // (2^-23) * 0.5 + 1 = 1 + 2^-24: a double; as a float it would be a tie, rounded to 1.
    const float one_up = 1.0f + 0x1p-23f;
    CHECK(m::lerp_scalar(1.0f, one_up, 0.5f) == 1.0 + 0x1p-24);
}

TEST_CASE("math: lerp_color interpolates each 0x00RRGGBB channel and rounds ties to even") {
    CHECK(m::lerp_color(0x000000, 0xFF8040, 0.5f) == 0x7F4020u);
    CHECK(m::lerp_color(0x000000, 0x000041, 0.5f) == 0x000020u);   // 32.5 -> 32
    CHECK(m::lerp_color(0x000000, 0x000043, 0.5f) == 0x000022u);   // 33.5 -> 34
    CHECK(m::lerp_color(0xFFFFFF, 0x000000, 0.5f) == 0x7F7F7Fu);   // -127.5 -> -128 in blue
    CHECK(m::lerp_color(0x123456, 0xABCDEF, 0.0f) == 0x123456u);
    CHECK(m::lerp_color(0x123456, 0xABCDEF, 1.0f) == 0xABCDEFu);
}

TEST_CASE("math: clamps, signed, unsigned and float (MAXSS then MINSS)") {
    MathFixture f;
    CHECK(m::clamp_int(10, -5, 20) == 10);
    CHECK(m::clamp_int(10, -5, -9) == -5);
    CHECK(m::clamp_int(10, -5, 3) == 3);
    CHECK(m::clamp_uint(10, 5, 0xFFFFFFFFu) == 10u);
    CHECK(m::clamp_uint(10, 5, 2) == 5u);
    CHECK(m::clamp_float(5.0f, 0.0f, 1.0f) == 1.0f);
    CHECK(f.result() == 1.0f);
    CHECK(m::clamp_float(-1.0f, 0.0f, 1.0f) == 0.0f);
    CHECK(m::clamp_float(kNaN, 0.0f, 1.0f) == 0.0f);    // MAXSS gives its source for NaN
    CHECK(m::clamp_float(0.5f, kNaN, 1.0f) == 1.0f);    // then MINSS gives its source for NaN
}
