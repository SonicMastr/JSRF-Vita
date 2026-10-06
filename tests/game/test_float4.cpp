// Float4 (spec M9-D5): the native backend (SSE, NEON or scalar) gives the scalar reference's result bit for bit, for
// every operation, over finite values, zeros, infinities and denormals. NaNs are left out: their payloads are outside
// the contract (M9-D6 g).
#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <ios>
#include <string>
#include <vector>

#include "game/float4.h"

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
