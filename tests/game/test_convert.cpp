// Conversions to integers with x86's results (spec M10-D3): round_to_int32 is CVTSS2SI and FISTP under
// round-to-nearest-even, truncate_to_int32 is CVTTSS2SI; both give 0x80000000 (INT32_MIN, x86's "integer indefinite")
// for NaN, infinities and results outside int32, where a C++ cast is undefined and ARM saturates.
#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

#include "game/convert.h"

#if defined(_M_IX86) || defined(_M_X64) || defined(__SSE__)
#include <xmmintrin.h>
#define JSRF_TEST_HAS_SSE 1
#endif

using game::round_to_int32;
using game::truncate_to_int32;

namespace {

constexpr int32_t kIndefinite = std::numeric_limits<int32_t>::min();
const double kNaN = std::numeric_limits<double>::quiet_NaN();
const double kInf = std::numeric_limits<double>::infinity();

}  // namespace

TEST_CASE("convert: round_to_int32 rounds ties to even") {
    CHECK(round_to_int32(0.5) == 0);
    CHECK(round_to_int32(1.5) == 2);
    CHECK(round_to_int32(2.5) == 2);
    CHECK(round_to_int32(-0.5) == 0);
    CHECK(round_to_int32(-1.5) == -2);
    CHECK(round_to_int32(-2.5) == -2);
    CHECK(round_to_int32(0.4999999) == 0);
    CHECK(round_to_int32(1e9) == 1000000000);
    CHECK(round_to_int32(-1234.75) == -1235);
}

TEST_CASE("convert: round_to_int32 gives 0x80000000 when the rounded value does not fit, or for NaN and infinities") {
    CHECK(round_to_int32(2147483647.0) == 2147483647);
    CHECK(round_to_int32(2147483647.4) == 2147483647);
    CHECK(round_to_int32(2147483647.5) == kIndefinite);   // rounds to 2^31 (even): out of range
    CHECK(round_to_int32(-2147483648.0) == kIndefinite);  // in range: INT32_MIN itself
    CHECK(round_to_int32(-2147483648.5) == kIndefinite);  // rounds to -2^31 (even): in range, the same value
    CHECK(round_to_int32(4e9) == kIndefinite);
    CHECK(round_to_int32(kNaN) == kIndefinite);
    CHECK(round_to_int32(kInf) == kIndefinite);
    CHECK(round_to_int32(-kInf) == kIndefinite);
}

TEST_CASE("convert: truncate_to_int32 rounds toward zero, with the same out-of-range result") {
    CHECK(truncate_to_int32(1.7) == 1);
    CHECK(truncate_to_int32(-1.7) == -1);
    CHECK(truncate_to_int32(-0.9) == 0);
    CHECK(truncate_to_int32(2147483647.9) == 2147483647);
    CHECK(truncate_to_int32(2147483648.0) == kIndefinite);
    CHECK(truncate_to_int32(-2147483648.9) == -2147483647 - 1);
    CHECK(truncate_to_int32(-2147483649.0) == kIndefinite);
    CHECK(truncate_to_int32(kNaN) == kIndefinite);
    CHECK(truncate_to_int32(-kInf) == kIndefinite);
}

#if defined(JSRF_TEST_HAS_SSE)
TEST_CASE("convert: both agree with the x86 instructions on floats, including the edges") {
    std::vector<float> values = {0.5f, 1.5f, 2.5f, -0.5f, -2.5f, 3.75f, -3.75f, 2147483520.0f, 2147483648.0f,
                                 -2147483648.0f, -2147483904.0f, 1e20f, -1e20f, 0.0f, -0.0f,
                                 std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()};
    uint32_t state = 0x2468ACE0;   // and pseudo-random bit patterns (a fixed LCG)
    while (values.size() < 20000) {
        state = state * 1664525u + 1013904223u;
        float f;
        std::memcpy(&f, &state, 4);
        values.push_back(f);
    }
    for (float f : values) {
        const __m128 v = _mm_set_ss(f);
        CHECK(round_to_int32(f) == _mm_cvtss_si32(v));    // CVTSS2SI, MXCSR at its default: nearest even
        CHECK(truncate_to_int32(f) == _mm_cvttss_si32(v));   // CVTTSS2SI
    }
}
#endif
