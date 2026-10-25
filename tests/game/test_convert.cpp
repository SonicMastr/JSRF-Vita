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

// The CRT's _ftol (0x0017C3E8, spec M11-D6): ST0 at the game's 53-bit precision, truncated to EDX:EAX. It rounds with
// FISTP and then steps one toward zero when the rounding went away from it, so the result is the truncation; FISTP's
// 0x8000000000000000 comes back unchanged for NaN, infinities and values outside int64.
TEST_CASE("convert: truncate_to_int64 is _ftol: toward zero, 0x8000000000000000 out of range") {
    const int64_t indefinite = std::numeric_limits<int64_t>::min();
    CHECK(game::truncate_to_int64(2.5) == 2);       // FISTP gives 2 (ties to even): kept
    CHECK(game::truncate_to_int64(3.5) == 3);       // FISTP gives 4: one step back toward zero
    CHECK(game::truncate_to_int64(-2.5) == -2);
    CHECK(game::truncate_to_int64(-3.5) == -3);
    CHECK(game::truncate_to_int64(-0.75) == 0);
    CHECK(game::truncate_to_int64(4294967296.75) == 4294967296);   // beyond int32
    CHECK(game::truncate_to_int64(-1e15 - 0.5) == -1000000000000000);
    CHECK(game::truncate_to_int64(9223372036854774784.0) == 9223372036854774784);   // 2^63 - 1024, the largest double below 2^63
    CHECK(game::truncate_to_int64(9223372036854775808.0) == indefinite);            // 2^63
    CHECK(game::truncate_to_int64(-9223372036854775808.0) == indefinite);           // -2^63 fits: the same bits
    CHECK(game::truncate_to_int64(-9223372036854777856.0) == indefinite);           // below -2^63
    CHECK(game::truncate_to_int64(kNaN) == indefinite);
    CHECK(game::truncate_to_int64(kInf) == indefinite);
    CHECK(game::truncate_to_int64(-kInf) == indefinite);
    // A caller that reads only EAX gets the low dword, which is not truncate_to_int32's result outside int32.
    CHECK(uint32_t(game::truncate_to_int64(4294967296.75)) == 0u);
    CHECK(truncate_to_int32(4294967296.75) == kIndefinite);
    CHECK(uint32_t(game::truncate_to_int64(kNaN)) == 0u);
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

// round_to_int32 and truncate_to_int32 are computed without std::nearbyint and std::trunc, which are library routines on
// the Cortex-A9; on every target they must give exactly what those give, then the same range check. Doubles, because
// the translation's FISTP and the decompiled code pass doubles: ties and their neighbours, the edges of int32, 2^52 and
// 2^53, and pseudo-random bit patterns.
TEST_CASE("convert: round_to_int32 and truncate_to_int32 give std::nearbyint's and std::trunc's result on doubles") {
    const auto reference_round = [](double v) {
        const double r = std::nearbyint(v);
        return r >= -2147483648.0 && r <= 2147483647.0 ? int32_t(r) : kIndefinite;
    };
    const auto reference_truncate = [](double v) {
        const double r = std::trunc(v);
        return r >= -2147483648.0 && r <= 2147483647.0 ? int32_t(r) : kIndefinite;
    };
    std::vector<double> values = {0.0, -0.0, 0.5, -0.5, 1.5, -1.5, 2.5, -2.5, 0.49999999999999994, -0.49999999999999994,
                                  2147483647.5, 2147483646.5, -2147483648.5, -2147483647.5, -2147483649.5,
                                  2147483648.0, -2147483649.0, 2147483647.9999998, -2147483648.9999998,
                                  4503599627370495.5, -4503599627370495.5, 4503599627370496.0, 4503599627370497.0,
                                  9007199254740993.0, 1e300, -1e300, 5e-324, -5e-324, kNaN, kInf, -kInf};
    for (double base : {0.5, 1.5, 1e6 + 0.5, 4503599627370495.0}) {
        for (double v : {std::nextafter(base, 0.0), base, std::nextafter(base, 1e300)}) {
            values.push_back(v);
            values.push_back(-v);
        }
    }
    uint64_t state = 0x0123456789ABCDEFull;   // a fixed 64-bit LCG over raw bit patterns, and over scaled small values
    while (values.size() < 40000) {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        double d;
        std::memcpy(&d, &state, 8);
        values.push_back(d);
        values.push_back(double(int64_t(state >> 20) - (int64_t(1) << 43)) / 1024.0);   // within int32's range and beyond
    }
    for (double v : values) {
        INFO(v);
        CHECK(round_to_int32(v) == reference_round(v));
        CHECK(truncate_to_int32(v) == reference_truncate(v));
    }
}

// Spec M22-R8: the float overloads (the magic-number rounding below 2^22, the float-domain bounds) equal the double
// versions they replace on every float pattern a stride of 1,009 visits (4.26 million of them, all exponents) and at the
// edges: the ties either side of 2^22, 2^22 itself and its neighbours, and the largest floats that fit an int32.
TEST_CASE("convert: the float overloads equal the double versions") {
    const auto check = [](float f) {
        CHECK(round_to_int32(f) == round_to_int32(static_cast<double>(f)));
        CHECK(truncate_to_int32(f) == truncate_to_int32(static_cast<double>(f)));
    };
    for (uint64_t pattern = 0; pattern < 0x100000000ull; pattern += 1009) {
        const uint32_t bits = uint32_t(pattern);
        float f;
        std::memcpy(&f, &bits, 4);
        const int32_t a = round_to_int32(f), b = round_to_int32(static_cast<double>(f));
        const int32_t c = truncate_to_int32(f), d = truncate_to_int32(static_cast<double>(f));
        if (a != b || c != d) {
            INFO("bits " << bits);
            CHECK(a == b);
            CHECK(c == d);
        }
    }
    const float edges[] = {4194303.5f,    4194303.0f,  4194304.0f,  4194305.0f,  -4194303.5f, -4194304.0f, -4194305.0f,
                           4194302.5f,    -4194302.5f, 8388607.5f,  0.5f,        1.5f,        2.5f,        -0.5f,
                           -0.0f,         0.49999997f, 2147483520.0f, -2147483648.0f, 2147483648.0f, -2147483904.0f};
    for (float f : edges) check(f);
    check(std::numeric_limits<float>::quiet_NaN());
    check(std::numeric_limits<float>::infinity());
    check(-std::numeric_limits<float>::infinity());
    // The ties at every magnitude below 2^22: k + 0.5 rounds to the even neighbour.
    for (int32_t k = -3000; k < 3000; ++k) check(float(k) + 0.5f);
}
