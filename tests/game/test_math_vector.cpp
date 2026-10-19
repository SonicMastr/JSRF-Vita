// The math library's vector functions (spec M10 §4, plan Task 4). Sums of squares use values where the original's
// grouping, (x*x + y*y) + z*z, rounds differently from another: x = 10000 and y = z = 1.5 give (1e8 + 2.25) + 2.25 =
// 1e8, where 1e8 + (2.25 + 2.25) would round up to 1e8 + 8.
#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>

#include "game/float4.h"
#include "math/vector_fast_path.h"
#include "math_fixture.h"

namespace m = game::math;
using game::Vector3;
using test_support::bits_of;
using test_support::MathFixture;

namespace {

constexpr float k1e8 = 100000000.0f;

void check_vector(const Vector3& v, float x, float y, float z) {
    CHECK(v.x == x);
    CHECK(v.y == y);
    CHECK(v.z == z);
}

}  // namespace

TEST_CASE("math: add, subtract, scale and their in-place forms") {
    const Vector3 a = {1.5f, -2.0f, 4.0f}, b = {0.25f, 3.0f, -1.0f};
    Vector3 out = {};
    m::add(&out, &a, &b);
    check_vector(out, 1.75f, 1.0f, 3.0f);
    m::subtract(&out, &a, &b);
    check_vector(out, 1.25f, -5.0f, 5.0f);
    m::scale(&out, &a, -2.0f);
    check_vector(out, -3.0f, 4.0f, -8.0f);
    Vector3 c = a;
    m::add_in_place(&c, &b);
    check_vector(c, 1.75f, 1.0f, 3.0f);
    m::subtract_in_place(&c, &b);
    check_vector(c, 1.5f, -2.0f, 4.0f);
    m::add_scaled_in_place(&c, &b, 4.0f);   // b * 4 + c
    check_vector(c, 2.5f, 10.0f, 0.0f);
    m::lerp(&out, &a, &b, 0.5f);            // (b - a) * 0.5 + a
    check_vector(out, 0.875f, 0.5f, 1.5f);
    // An output may be an input: all inputs are read first.
    Vector3 d = a;
    m::add(&d, &d, &d);
    check_vector(d, 3.0f, -4.0f, 8.0f);
}

TEST_CASE("math: cross is a x b") {
    const Vector3 x = {1, 0, 0}, y = {0, 1, 0};
    Vector3 out = {};
    m::cross(&out, &x, &y);
    check_vector(out, 0, 0, 1);
    const Vector3 a = {2, 3, 4}, b = {5, 6, 7};
    m::cross(&out, &a, &b);
    check_vector(out, 3 * 7 - 6 * 4, 4 * 5 - 7 * 2, 2 * 6 - 5 * 3);   // (-3, 6, -3)
}

TEST_CASE("math: lerp accepts packed vectors and overlapping output") {
    const Vector3 a = {1.5f, -2.0f, 4.0f}, b = {0.25f, 3.0f, -1.0f};
    for (size_t offset = 1; offset != 4; ++offset) {
        alignas(Vector3) uint8_t from[sizeof(Vector3) + 4] = {};
        alignas(Vector3) uint8_t to[sizeof(Vector3) + 4] = {};
        alignas(Vector3) uint8_t output[sizeof(Vector3) + 4] = {};
        std::memcpy(from + offset, &a, sizeof a);
        std::memcpy(to + offset, &b, sizeof b);
        auto* pa = reinterpret_cast<Vector3*>(from + offset);
        auto* pb = reinterpret_cast<Vector3*>(to + offset);
        auto* po = reinterpret_cast<Vector3*>(output + offset);
        m::lerp(po, pa, pb, 0.5f);
        Vector3 actual;
        std::memcpy(&actual, output + offset, sizeof actual);
        check_vector(actual, 0.875f, 0.5f, 1.5f);
        m::lerp(pa, pa, pb, 0.5f);
        std::memcpy(&actual, from + offset, sizeof actual);
        check_vector(actual, 0.875f, 0.5f, 1.5f);
        m::lerp(pb, pb, pb, 0.5f);
        std::memcpy(&actual, to + offset, sizeof actual);
        check_vector(actual, b.x, b.y, b.z);
        CHECK(output[0] == 0);
        CHECK(output[offset + sizeof(Vector3)] == 0);
    }
}

TEST_CASE("math: lengths and distances sum (x*x + y*y) + z*z and store their result at 0x00264BB4") {
    MathFixture f;
    const Vector3 v = {10000.0f, 1.5f, 1.5f};
    CHECK(m::length_squared(&v) == k1e8);
    CHECK(f.result() == k1e8);
    CHECK(m::length(&v) == 10000.0f);
    const Vector3 origin = {0, 0, 0};
    CHECK(m::distance_squared(&v, &origin) == k1e8);
    const Vector3 p = {4, 1, -2}, q = {1, 5, -2};
    CHECK(m::distance(&p, &q) == 5.0f);
    CHECK(f.result() == 5.0f);
    // Horizontal: x and z only.
    const Vector3 h1 = {3, 100, 0}, h2 = {0, -7, 4};
    CHECK(m::horizontal_distance(&h1, &h2) == 5.0f);
    CHECK(m::horizontal_distance_squared(&h1, &h2) == 25.0f);
    CHECK(f.result() == 25.0f);
}

TEST_CASE("math: the normalizes multiply by the rsqrt estimate of the squared length (spec M10-D1)") {
    MathFixture f;
    const Vector3 v = {3, 4, 12};   // length 13
    const float r = game::rsqrt_estimate(169.0f);
    Vector3 out = {};
    m::normalize(&out, &v);
    check_vector(out, 3 * r, 4 * r, 12 * r);
    CHECK(std::fabs(out.z - 12.0f / 13.0f) < 1e-3f);
    CHECK(m::normalize_and_length(&out, &v) == 13.0f);
    CHECK(f.result() == 13.0f);
    check_vector(out, 3 * r, 4 * r, 12 * r);
    m::normalize_to(&out, &v, 2.0f);   // the estimate is scaled by the length first
    const float r2 = r * 2.0f;
    check_vector(out, 3 * r2, 4 * r2, 12 * r2);
}

TEST_CASE("math: zero-vector normalizers retain SSE negative indefinite bits") {
    MathFixture f;
    // 0x0014C43E RSQRTSS(0) gives infinity; MULSS of each zero component
    // gives negative indefinite. M15's default route reaches this with -0.
    for (float zero : {0.0f, -0.0f}) {
        const Vector3 source = {zero, zero, zero};
        Vector3 result;
        m::normalize(&result, &source);
        CHECK(bits_of(result.x) == 0xFFC00000u);
        CHECK(bits_of(result.y) == 0xFFC00000u);
        CHECK(bits_of(result.z) == 0xFFC00000u);
        CHECK(bits_of(m::normalize_and_length(&result, &source)) == 0u);
        CHECK(bits_of(f.result()) == 0u);
        CHECK(bits_of(result.x) == 0xFFC00000u);
        CHECK(bits_of(result.y) == 0xFFC00000u);
        CHECK(bits_of(result.z) == 0xFFC00000u);
        m::normalize_to(&result, &source, 1.0f);
        CHECK(bits_of(result.x) == 0xFFC00000u);
        CHECK(bits_of(result.y) == 0xFFC00000u);
        CHECK(bits_of(result.z) == 0xFFC00000u);
    }
}

TEST_CASE("math: dot is the x87's, returned unrounded as a double (spec M10-D6)") {
    // 4097^2 = 16785409 needs 25 bits: exact in double, not in float.
    const Vector3 a = {4097, 4097, 1}, b = {4097, 4097, 1};
    CHECK(m::dot(&a, &b) == 33570819.0);
    const Vector3 c = {1, 2, 3}, d = {4, -5, 6};
    CHECK(m::dot(&c, &d) == 12.0);
}

TEST_CASE("math: rotate_y uses the angle table: (z*sin + x*cos, y, z*cos - x*sin)") {
    MathFixture f;
    f.set_angle(0x10, 0.5f, 0.75f);
    const Vector3 v = {2, 7, 4};
    Vector3 out = {};
    m::rotate_y(&out, &v, 0x10);
    check_vector(out, 4 * 0.5f + 2 * 0.75f, 7, 4 * 0.75f - 2 * 0.5f);   // (3.5, 7, 2)
    // A negative angle indexes the table as the original's SAR and AND do: -16 selects entry 0xFFF.
    f.set_angle(-16, 1.0f, 0.0f);
    m::rotate_y(&out, &v, -16);
    check_vector(out, 4, 7, -2);
}

TEST_CASE("math: negate flips the sign bits, so zeros and NaNs keep their payloads") {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const Vector3 v = {1.5f, 0.0f, nan};
    Vector3 out = {};
    m::negate(&out, &v);
    CHECK(out.x == -1.5f);
    CHECK(bits_of(out.y) == 0x80000000u);
    CHECK(bits_of(out.z) == (bits_of(nan) ^ 0x80000000u));
}

// The fast path of spec M18-D8 (float4.h): the sums of squares and the normalizations' products are computed in plain
// float and tested for NaN once; a NaN computes them again with SSE's rule after each operation. Over vectors drawn
// from ordinary floats and special values (NaNs of both signs, quiet and signalling, infinities whose squares sum to
// inf and whose products with 0 are invalid, signed zeros, denormals, values whose squares underflow or overflow),
// every result's bits must be the per-operation chain's.
namespace {

const uint32_t kVectorSpecials[] = {0x7FC00000, 0xFFC00000, 0x7FC12345, 0xFFE54321, 0x7F812345, 0xFF800001,
                                    0x7F800000, 0xFF800000, 0x00000000, 0x80000000, 0x00000001, 0x807FFFFF,
                                    0x00800000, 0x1E3CE508, 0x7F7FFFFF, 0x60AD78EC, 0x461C4000, 0x3FC00000};

float vector_value(uint32_t& state, uint32_t special_one_in) {
    state = state * 1664525u + 1013904223u;
    const uint32_t r = state ^ (state >> 15);
    state = state * 1664525u + 1013904223u;
    const uint32_t s = state ^ (state >> 15);
    float f;
    if (r % special_one_in == 0) {
        std::memcpy(&f, &kVectorSpecials[s % (sizeof kVectorSpecials / sizeof kVectorSpecials[0])], 4);
    } else {
        const uint32_t b = (s & 0x80000000u) | ((119 + (s >> 24) % 17) << 23) | (r & 0x007FFFFFu);
        std::memcpy(&f, &b, 4);
    }
    return f;
}

float squares_per_operation(float x, float y, float z) {
    return game::sse_add(game::sse_add(game::sse_multiply(x, x), game::sse_multiply(y, y)), game::sse_multiply(z, z));
}

void check_bits(float got, float want, const char* what, int which) {
    if (bits_of(got) != bits_of(want)) {
        char text[64];
        std::snprintf(text, sizeof text, " case %d: got 0x%08X, want 0x%08X", which, static_cast<unsigned>(bits_of(got)),
                      static_cast<unsigned>(bits_of(want)));
        FAIL(std::string(what) << text);
    }
}

}  // namespace

TEST_CASE("math fast path: lengths, distances and normalizations give the per-operation chain's bits") {
    MathFixture f;
    for (uint32_t special_one_in : {1u << 30, 5u, 2u, 1u}) {
        uint32_t state = 0xC0FFEE + special_one_in;
        for (int i = 0; i < 2000; ++i) {
            const Vector3 v = {vector_value(state, special_one_in), vector_value(state, special_one_in),
                               vector_value(state, special_one_in)};
            const Vector3 w = {vector_value(state, special_one_in), vector_value(state, special_one_in),
                               vector_value(state, special_one_in)};
            const float squared = squares_per_operation(v.x, v.y, v.z);
            check_bits(m::length_squared(&v), squared, "length_squared", i);
            check_bits(f.result(), squared, "length_squared's result dword", i);
            check_bits(m::length(&v), std::sqrt(squared), "length", i);
            const float dx = v.x - w.x, dy = v.y - w.y, dz = v.z - w.z;
            check_bits(m::distance_squared(&v, &w), squares_per_operation(dx, dy, dz), "distance_squared", i);
            check_bits(m::distance(&v, &w), std::sqrt(squares_per_operation(dx, dy, dz)), "distance", i);

            const float r = game::rsqrt_estimate(squared);
            Vector3 out = {};
            m::normalize(&out, &v);
            check_bits(out.x, game::sse_multiply(v.x, r), "normalize x", i);
            check_bits(out.y, game::sse_multiply(v.y, r), "normalize y", i);
            check_bits(out.z, game::sse_multiply(v.z, r), "normalize z", i);
            check_bits(m::normalize_and_length(&out, &v), game::sse_sqrt(squared), "normalize_and_length", i);
            check_bits(out.z, game::sse_multiply(v.z, r), "normalize_and_length z", i);
            const float length = w.x;
            const float scaled = game::sse_multiply(r, length);
            m::normalize_to(&out, &v, length);
            check_bits(out.x, game::sse_multiply(v.x, scaled), "normalize_to x", i);
            check_bits(out.y, game::sse_multiply(v.y, scaled), "normalize_to y", i);
            check_bits(out.z, game::sse_multiply(v.z, scaled), "normalize_to z", i);
        }
    }
}

// On SSE hardware a plain float's NaNs already follow SSE's rule but where a compiler swaps a commutative operation's
// operands, so the test above would mostly pass without the recomputation. math/vector_fast_path.h's helpers are
// templates on the arithmetic type for this: run with PoisonedFloat, whose NaN results are kPoison (a NaN neither SSE's
// rule nor any kVectorSpecials entry gives), a missing recomputation fails on every target.
namespace {

constexpr uint32_t kPoison = 0x7FDEAD00;

struct PoisonedFloat {
    float value;
    PoisonedFloat(float v) : value(v) {}   // implicit, as the helpers convert their float inputs
    explicit operator float() const { return value; }

    friend PoisonedFloat operator+(PoisonedFloat a, PoisonedFloat b) { return poisoned(a.value + b.value); }
    friend PoisonedFloat operator*(PoisonedFloat a, PoisonedFloat b) { return poisoned(a.value * b.value); }

    static PoisonedFloat poisoned(float result) {
        if ((bits_of(result) & 0x7FFFFFFFu) > 0x7F800000u) std::memcpy(&result, &kPoison, sizeof result);
        return result;
    }
};

}  // namespace

TEST_CASE("math fast path: the sums of squares and the products compute a NaN result again (poisoned float)") {
    namespace fp = game::math::fast_path;
    CHECK(bits_of(float(PoisonedFloat(0.0f) * PoisonedFloat(std::numeric_limits<float>::infinity()))) == kPoison);
    for (uint32_t special : kVectorSpecials) CHECK((special | 0x00400000u) != kPoison);
    for (uint32_t special_one_in : {1u << 30, 5u, 2u, 1u}) {
        uint32_t state = 0xBEEF + special_one_in;
        for (int i = 0; i < 2000; ++i) {
            const Vector3 v = {vector_value(state, special_one_in), vector_value(state, special_one_in),
                               vector_value(state, special_one_in)};
            const float r = vector_value(state, special_one_in);
            check_bits(fp::squared_length<PoisonedFloat>(v.x, v.y, v.z), squares_per_operation(v.x, v.y, v.z),
                       "squared_length (poisoned)", i);
            const Vector3 n = fp::scaled<PoisonedFloat>(v, r);
            check_bits(n.x, game::sse_multiply(v.x, r), "scaled x (poisoned)", i);
            check_bits(n.y, game::sse_multiply(v.y, r), "scaled y (poisoned)", i);
            check_bits(n.z, game::sse_multiply(v.z, r), "scaled z (poisoned)", i);
        }
    }
}
