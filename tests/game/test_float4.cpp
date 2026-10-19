// Float4 (spec M9-D5): the native backend (SSE, NEON or scalar) gives the scalar reference's result bit for bit, for
// every operation, over finite values, zeros, infinities and denormals. NaNs are left out: their payloads are outside
// the contract (M9-D6 g).
#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ios>
#include <string>
#include <vector>

#include "game/float4.h"

#if defined(JSRF_FLOAT4_SSE)
#include <xmmintrin.h>
#endif

using game::Float4;
using game::Float4Scalar;

namespace {

uint32_t bits(float f) {
    uint32_t b;
    std::memcpy(&b, &f, 4);
    return b;
}

float from_bits(uint32_t b) {
    float f;
    std::memcpy(&f, &b, 4);
    return f;
}

// The test inputs: edge values, then pseudo-random bit patterns (a fixed LCG, so every run and every target uses the
// same values) with NaNs replaced by their exponent-only neighbour, infinity.
std::vector<float> inputs() {
    std::vector<float> v = {0.0f, -0.0f, 1.0f, -1.0f, 0.1f, 3.0f, 1e-38f, -1e-38f,
                            from_bits(0x00000001), from_bits(0x807FFFFF),   // the smallest and largest denormals
                            from_bits(0x7F7FFFFF), from_bits(0xFF7FFFFF),   // the largest finite values
                            INFINITY, -INFINITY, 16777216.0f, 16777217.0f, 1.0f / 3.0f, 65535.0f};
    uint32_t state = 0x12345678;
    while (v.size() < 10000) {
        state = state * 1664525u + 1013904223u;
        uint32_t b = state;
        if ((b & 0x7F800000u) == 0x7F800000u) b &= 0xFF800000u;   // NaN -> infinity
        v.push_back(from_bits(b));
    }
    return v;
}

// Every lane of `n` equals the reference's, bit for bit.
void check_same(const Float4& n, const Float4Scalar& r, const char* what) {
    float out[4];
    n.store(out);
    for (int i = 0; i < 4; ++i) {
        if (bits(out[i]) != bits(r.v[i])) {
            FAIL(what << " lane " << i << ": native " << out[i] << " (0x" << std::hex << bits(out[i])
                      << "), reference " << r.v[i] << " (0x" << bits(r.v[i]) << ")");
        }
    }
}

// a * b + c, compiled as written. With contraction allowed, a compiler targeting FMA hardware may fuse it into one
// rounding (spec M9-D6 a forbids that).
float multiply_add(float a, float b, float c) {
    return a * b + c;
}

}  // namespace

// The build checks of spec M9-D5: a target that asks for the ARMv7 NEON backend must get it.
#if defined(JSRF_FLOAT4_ARMV7_NEON) && !defined(JSRF_FLOAT4_SCALAR) && !defined(JSRF_FLOAT4_NEON)
#error "JSRF_FLOAT4_ARMV7_NEON is set but NEON is not enabled (-mfpu=neon)"
#endif

TEST_CASE("float and Float4 arithmetic round after the multiply and after the add: no fused multiply-add (M9-D6 a)") {
    // a = b = 1 + 2^-12 and c = -(1 + 2^-11): a * b = 1 + 2^-11 + 2^-24 exactly, which rounds to 1 + 2^-11 (a tie, to
    // even), so a * b + c is 0; fused, it would be the exact 2^-24. The inputs are volatile so nothing is folded at
    // compile time.
    volatile float va = 1.0f + 0x1p-12f, vc = -(1.0f + 0x1p-11f);
    const float a = va, c = vc;
    CHECK(multiply_add(a, a, c) == 0.0f);
    CHECK((Float4::splat(a) * Float4::splat(a) + Float4::splat(c)).lane<0>() == 0.0f);
    CHECK((Float4Scalar::splat(a) * Float4Scalar::splat(a) + Float4Scalar::splat(c)).lane<0>() == 0.0f);
}

TEST_CASE("portable SSE results preserve operand NaNs and use x86 indefinite for invalid arithmetic") {
    const float arm_nan = from_bits(0x7FC00000);
    const float first = from_bits(0x7FC12345);
    const float second = from_bits(0xFFA54321);
    CHECK(bits(game::detail::sse_arithmetic_result(arm_nan, 0.0f, INFINITY)) == 0xFFC00000);
    CHECK(bits(game::detail::sse_arithmetic_result(arm_nan, first, second)) == 0x7FC12345);
    CHECK(bits(game::detail::sse_arithmetic_result(arm_nan, 1.0f, second)) == 0xFFE54321);
    CHECK(bits(game::detail::sse_arithmetic_result(-0.0f, 0.0f, -1.0f)) == 0x80000000);
    CHECK(bits(game::detail::sse_arithmetic_result(from_bits(0x800030A6), 1.0f, 1.0f)) == 0x800030A6);
    volatile float zero=0.0f, infinity=INFINITY;
    CHECK(bits(game::sse_multiply(zero, infinity)) == 0xFFC00000);
    CHECK(bits(game::sse_divide(zero, zero)) == 0xFFC00000);
    CHECK(bits(game::sse_sqrt(-1.0f)) == 0xFFC00000);
}

// The translation's SSE helpers give `a op b` SSE's NaN priority on every host. A host compiler may emit the hardware
// operation with the operands swapped (the x86 hybrid's translation of 0x001BAC00 did, so dogenzaka_stage.txt's frame
// 11,459 differed from the original and from jsrf-native's x64 run), so the hardware result alone does not decide:
// given the swapped operation's result, the helper still returns the first operand's NaN.
TEST_CASE("the SSE result helper keeps the first operand's NaN even when the hardware swapped the operands") {
    const float first = from_bits(0x7FC00000);    // a positive quiet NaN
    const float second = from_bits(0xFFC00000);   // FP indefinite
    const float swapped = second;                  // what MULSS second, first returns
    CHECK(bits(game::detail::host_sse_result(swapped, first, second)) == 0x7FC00000);
    CHECK(bits(game::detail::host_sse_result(from_bits(0xFFC00001), 1.0f, from_bits(0xFFC00001))) == 0xFFC00001);
    CHECK(bits(game::detail::host_sse_result(2.5f, 1.0f, 1.5f)) == bits(2.5f));
}

TEST_CASE("Float4 invalid arithmetic agrees with the scalar SSE result bits") {
    // Force real arithmetic: Clang folds constant invalid expressions to its own positive NaN.
    volatile float input_a[4] = {INFINITY, -INFINITY, 0.0f, 1.0f};
    volatile float input_b[4] = {-INFINITY, INFINITY, INFINITY, 1.0f};
    float a[4], b[4];
    for (unsigned lane = 0; lane < 4; ++lane) {
        a[lane] = input_a[lane];
        b[lane] = input_b[lane];
    }
    float sum[4], product[4];
    const auto va = Float4::load(a), vb = Float4::load(b);
    (va + vb).store(sum);
    (va * vb).store(product);
    check_same(va + vb, Float4Scalar::load(a) + Float4Scalar::load(b), "invalid sum");
    check_same(va * vb, Float4Scalar::load(a) * Float4Scalar::load(b), "invalid product");
    CHECK(bits(sum[0]) == 0xFFC00000);
    CHECK(bits(sum[1]) == 0xFFC00000);
    CHECK(bits(product[2]) == 0xFFC00000);
    CHECK(sum[3] == 2.0f);
    CHECK(product[3] == 1.0f);
}

TEST_CASE("Float4: the backend matches the scalar reference bit for bit") {
    MESSAGE("Float4 backend: " << std::string(game::float4_backend()));
    const std::vector<float> in = inputs();
    for (size_t i = 0; i + 8 <= in.size(); i += 8) {
        const float* a = &in[i];
        const float* b = &in[i + 4];
        const Float4 na = Float4::load(a), nb = Float4::load(b);
        const Float4Scalar ra = Float4Scalar::load(a), rb = Float4Scalar::load(b);
        check_same(na + nb, ra + rb, "add");
        check_same(na - nb, ra - rb, "sub");
        check_same(na * nb, ra * rb, "mul");
        check_same(Float4::splat(a[0]), Float4Scalar::splat(a[0]), "splat");
        // The shape the matrix code uses: (x * r0 + r3) + (y * r1 + z * r2), each step rounded.
        check_same((Float4::splat(a[1]) * na + nb) + (Float4::splat(a[2]) * nb + na),
                   (Float4Scalar::splat(a[1]) * ra + rb) + (Float4Scalar::splat(a[2]) * rb + ra), "chain");
    }
}

TEST_CASE("Float4: load and store at any alignment, and lanes") {
    float buffer[9] = {0, 1.5f, -2.25f, 3.0f, 1e-40f, 0, 0, 0, 0};
    const Float4 v = Float4::load(buffer + 1);   // 4-byte aligned only
    CHECK(v.lane<0>() == 1.5f);
    CHECK(v.lane<1>() == -2.25f);
    CHECK(v.lane<2>() == 3.0f);
    CHECK(bits(v.lane<3>()) == bits(1e-40f));   // a denormal survives a load and a lane read
    v.store(buffer + 5);
    CHECK(std::memcmp(buffer + 1, buffer + 5, 16) == 0);
}

TEST_CASE("Float4: the backend is the one this target should use") {
    const std::string backend = game::float4_backend();
#if defined(JSRF_FLOAT4_SCALAR)
    CHECK(backend == "scalar");
#elif defined(_M_IX86) || defined(_M_X64) || defined(__SSE__)
    CHECK(backend == "sse");
#elif defined(__aarch64__)
    CHECK(backend == "neon");
#else
    CHECK(!backend.empty());
#endif
}

TEST_CASE("Float4: shuffle and with_lane0 move lanes exactly, as the scalar reference does (spec M10-D5)") {
    const float values[4] = {1.5f, -2.25f, 1e-40f, 3.0f};
    const Float4 n = Float4::load(values);
    const Float4Scalar r = Float4Scalar::load(values);
    check_same(n.shuffle<1, 0, 2, 3>(), r.shuffle<1, 0, 2, 3>(), "shuffle 0xE1");
    check_same(n.shuffle<3, 3, 0, 2>(), r.shuffle<3, 3, 0, 2>(), "shuffle 3302");
    check_same(n.shuffle<0, 0, 0, 0>(), Float4Scalar::splat(1.5f), "shuffle 0000");
    check_same(n.with_lane0(7.0f), r.with_lane0(7.0f), "with_lane0");
    CHECK(n.with_lane0(7.0f).lane<1>() == -2.25f);
}

namespace {

// The estimate contract (spec M10-D1): within 1.5 * 2^-12 of the exact value, relatively.
void check_estimate(float estimate, double exact, float x, const char* what) {
    const double error = std::fabs((double(estimate) - exact) / exact);
    if (!(error <= 1.5 / 4096.0))
        FAIL(what << "(" << x << ") = " << estimate << ", exact " << exact << ", error " << error);
}

}  // namespace

TEST_CASE("Float4: the estimates are within x86's error bound, and their special values follow x86 (spec M10-D1)") {
    MESSAGE("estimates: " << std::string(game::float4_backend()));
    uint32_t state = 0x13579BDF;
    for (int i = 0; i < 20000; ++i) {
        state = state * 1664525u + 1013904223u;
        // Normal floats from 2^-100 to 2^100, either sign: no denormal input or result.
        const uint32_t exponent = 27 + (state >> 8) % 200;
        const uint32_t bits = (state & 0x80000000u) | (exponent << 23) | (state & 0x007FFFFFu);
        float x;
        std::memcpy(&x, &bits, 4);
        check_estimate(Float4::splat(x).reciprocal_estimate().lane<0>(), 1.0 / double(x), x, "Float4 rcp");
        check_estimate(game::reciprocal_estimate(x), 1.0 / double(x), x, "rcp");
        check_estimate(Float4Scalar::splat(x).reciprocal_estimate().lane<0>(), 1.0 / double(x), x, "scalar rcp");
        const float a = std::fabs(x);
        check_estimate(Float4::splat(a).rsqrt_estimate().lane<0>(), 1.0 / std::sqrt(double(a)), a, "Float4 rsqrt");
        check_estimate(game::rsqrt_estimate(a), 1.0 / std::sqrt(double(a)), a, "rsqrt");
        check_estimate(Float4Scalar::splat(a).rsqrt_estimate().lane<0>(), 1.0 / std::sqrt(double(a)), a,
                       "scalar rsqrt");
    }
    const float inf = INFINITY;
    for (const auto& estimate : {+[](float x) { return game::reciprocal_estimate(x); },
                                 +[](float x) { return Float4Scalar::splat(x).reciprocal_estimate().lane<0>(); }}) {
        CHECK(estimate(0.0f) == inf);
        CHECK(estimate(-0.0f) == -inf);
        CHECK(estimate(inf) == 0.0f);
        CHECK_FALSE(std::signbit(estimate(inf)));
        CHECK(std::signbit(estimate(-inf)));
    }
    for (const auto& estimate : {+[](float x) { return game::rsqrt_estimate(x); },
                                 +[](float x) { return Float4Scalar::splat(x).rsqrt_estimate().lane<0>(); }}) {
        CHECK(estimate(0.0f) == inf);
        CHECK(estimate(-0.0f) == -inf);
        CHECK(estimate(inf) == 0.0f);
        CHECK(std::isnan(estimate(-1.0f)));
    }
}

#if defined(JSRF_FLOAT4_SSE)
TEST_CASE("Float4: on SSE the estimates are the hardware's RCPSS and RSQRTSS, per lane as well") {
    uint32_t state = 0x0BADF00D;
    for (int i = 0; i < 5000; ++i) {
        state = state * 1664525u + 1013904223u;
        float x;
        std::memcpy(&x, &state, 4);
        const float rcp = _mm_cvtss_f32(_mm_rcp_ss(_mm_set_ss(x)));
        const float rsqrt = _mm_cvtss_f32(_mm_rsqrt_ss(_mm_set_ss(x)));
        CHECK(bits(game::reciprocal_estimate(x)) == bits(rcp));
        CHECK(bits(game::rsqrt_estimate(x)) == bits(rsqrt));
        CHECK(bits(Float4::splat(x).reciprocal_estimate().lane<2>()) == bits(rcp));   // RCPPS gives RCPSS's value
        CHECK(bits(Float4::splat(x).rsqrt_estimate().lane<3>()) == bits(rsqrt));
    }
}
#endif

// Float4Unchecked and Float4ScalarUnchecked (spec M18-D8, float4.h): the arithmetic without SSE's NaN rule. In an
// expression of +, - and *, a lane that is not NaN in the unchecked result equals the checked type's lane bit for bit,
// and the NaN lanes are the same lanes; that is what lets the matrix code test for NaN once and compute again only
// then. The inputs here include NaNs of both signs, quiet and signalling, the invalid operations 0 * inf and inf - inf,
// infinities, signed zeros and denormals.
namespace {

// Edge values, NaNs among them, then pseudo-random bit patterns (a fixed LCG), NaNs kept.
std::vector<float> inputs_with_nans() {
    std::vector<float> v = {0.0f, -0.0f, 1.0f, -1.0f, 1.5f, 3.0f, 1e-38f, -1e-38f,
                            from_bits(0x00000001), from_bits(0x807FFFFF), from_bits(0x00800000),
                            from_bits(0x7F7FFFFF), from_bits(0xFF7FFFFF), INFINITY, -INFINITY,
                            from_bits(0x7FC00000), from_bits(0xFFC00000), from_bits(0x7FC12345), from_bits(0xFFE54321),
                            from_bits(0x7F812345), from_bits(0xFF800001), 1e8f, 1.0f / 3.0f, 65535.0f};
    uint32_t state = 0x2468ACE1;
    while (v.size() < 12000) {
        state = state * 1664525u + 1013904223u;
        // One value in four from the edge values above, so they meet each other often; the rest random bits.
        if ((state >> 30) == 0) {
            v.push_back(v[(state >> 8) % 24]);
        } else {
            uint32_t b = state;
            state = state * 1664525u + 1013904223u;
            b ^= state >> 16;
            v.push_back(from_bits(b));
        }
    }
    return v;
}

bool is_nan(float f) {
    return (bits(f) & 0x7FFFFFFFu) > 0x7F800000u;
}

// Every lane: NaN in both or in neither, and equal bits when it is not NaN.
template <typename Unchecked, typename Checked>
void check_agrees(const Unchecked& u, const Checked& c, const char* what) {
    float fast[4], exact[4];
    u.store(fast);
    c.store(exact);
    bool any_nan = false, xyz_nan = false;
    for (int i = 0; i < 4; ++i) {
        if (is_nan(exact[i])) {
            any_nan = true;
            xyz_nan = xyz_nan || i < 3;
        }
        if (is_nan(fast[i]) != is_nan(exact[i]) || (!is_nan(exact[i]) && bits(fast[i]) != bits(exact[i]))) {
            char text[64];
            std::snprintf(text, sizeof text, " lane %d: unchecked 0x%08X, checked 0x%08X", i,
                          static_cast<unsigned>(bits(fast[i])), static_cast<unsigned>(bits(exact[i])));
            FAIL(std::string(what) << text);
        }
    }
    CHECK(u.has_nan() == any_nan);
    CHECK(u.has_nan_xyz() == xyz_nan);
}

// The expressions the matrix library computes, on the vector type V.
template <typename V>
V point_shape(const float* a, const V& r0, const V& r1, const V& r2, const V& r3) {
    return (V::splat(a[0]) * r0 + r3) + (V::splat(a[1]) * r1 + V::splat(a[2]) * r2);
}
template <typename V>
V back_shape(const float* a, const V& r0, const V& r1, const V& r2, const V& r3) {
    return (r3 - V::splat(a[0]) * r0) - (V::splat(a[1]) * r1 + V::splat(a[2]) * r2);
}
template <typename V>
V turn_shape(const float* a, const V& r0, const V& r1) {
    return V::splat(a[0]) * r0 - V::splat(a[1]) * r1;
}

template <typename Unchecked, typename Checked>
void check_shapes(const std::vector<float>& in) {
    for (size_t i = 0; i + 20 <= in.size(); i += 20) {
        const float* a = &in[i];
        const float* p = &in[i + 4];
        const Unchecked u0 = Unchecked::load(p), u1 = Unchecked::load(p + 4), u2 = Unchecked::load(p + 8),
                        u3 = Unchecked::load(p + 12);
        const Checked c0 = Checked::load(p), c1 = Checked::load(p + 4), c2 = Checked::load(p + 8),
                      c3 = Checked::load(p + 12);
        check_agrees(u0 + u1, c0 + c1, "add");
        check_agrees(u0 - u1, c0 - c1, "sub");
        check_agrees(u0 * u1, c0 * c1, "mul");
        check_agrees(point_shape(a, u0, u1, u2, u3), point_shape(a, c0, c1, c2, c3), "point");
        check_agrees(back_shape(a, u0, u1, u2, u3), back_shape(a, c0, c1, c2, c3), "back");
        check_agrees(turn_shape(a, u2, u3), turn_shape(a, c2, c3), "turn");
        // checked() hands the same lanes over: computing on from it is the checked type's own result.
        check_agrees(u0 + u1, (u0.checked() + u1.checked()), "checked");
    }
}

}  // namespace

TEST_CASE("Float4Unchecked agrees with Float4 on every lane that is not NaN, and on which lanes are (spec M18-D8)") {
    MESSAGE("Float4Unchecked backend: " << std::string(game::float4_backend()));
    check_shapes<game::Float4Unchecked, Float4>(inputs_with_nans());
}

TEST_CASE("Float4ScalarUnchecked agrees with Float4Scalar on every lane that is not NaN, and on which lanes are") {
    check_shapes<game::Float4ScalarUnchecked, Float4Scalar>(inputs_with_nans());
}

TEST_CASE("Float4Unchecked: has_nan finds a NaN in any lane, has_nan_xyz in lanes 0-2 only; numbers are not NaN") {
    const uint32_t nans[] = {0x7FC00000, 0xFFC00000, 0x7F800001, 0xFFFFFFFF, 0x7FC12345};
    const uint32_t numbers[] = {0x00000000, 0x80000000, 0x7F800000, 0xFF800000, 0x00000001, 0x807FFFFF, 0x7F7FFFFF};
    for (uint32_t number : numbers) {
        const float lanes[4] = {from_bits(number), from_bits(number), from_bits(number), from_bits(number)};
        CHECK_FALSE(game::Float4Unchecked::load(lanes).has_nan());
        CHECK_FALSE(game::Float4Unchecked::load(lanes).has_nan_xyz());
        CHECK_FALSE(game::Float4ScalarUnchecked::load(lanes).has_nan());
        CHECK_FALSE(game::Float4ScalarUnchecked::load(lanes).has_nan_xyz());
    }
    for (uint32_t nan : nans) {
        for (int lane = 0; lane < 4; ++lane) {
            float lanes[4] = {1.0f, -0.0f, INFINITY, 2.5f};
            lanes[lane] = from_bits(nan);
            CHECK(game::Float4Unchecked::load(lanes).has_nan());
            CHECK(game::Float4Unchecked::load(lanes).has_nan_xyz() == (lane < 3));
            CHECK(game::Float4ScalarUnchecked::load(lanes).has_nan());
            CHECK(game::Float4ScalarUnchecked::load(lanes).has_nan_xyz() == (lane < 3));
        }
    }
}

TEST_CASE("Float4Unchecked: load, store, splat, lanes and checked() copy values exactly") {
    const float values[4] = {1.5f, from_bits(0x80000001), -0.0f, from_bits(0x7FC12345)};
    float out[4];
    game::Float4Unchecked::load(values).store(out);
    CHECK(std::memcmp(values, out, sizeof out) == 0);
    game::Float4Unchecked::load(values).checked().store(out);
    CHECK(std::memcmp(values, out, sizeof out) == 0);
    game::Float4ScalarUnchecked::load(values).checked().store(out);
    CHECK(std::memcmp(values, out, sizeof out) == 0);
    const game::Float4Unchecked v = game::Float4Unchecked::load(values);
    CHECK(bits(v.lane<1>()) == 0x80000001u);
    CHECK(bits(v.lane<2>()) == 0x80000000u);
    CHECK(bits(game::Float4Unchecked::splat(-0.0f).lane<3>()) == 0x80000000u);
}
