// The axis-angle quaternion (0x00060220) and the perpendicular unit vector (0x0005FDB0), on the matrix fixture's guest
// memory (the constants at 0x001C4xxx, the angle table the sine and cosine read, and the result dword they write).
#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>

#include "math/math.h"
#include "matrix_fixture.h"
#include "model/model.h"

namespace md = game::model;

namespace {

uint32_t bits(float f) {
    uint32_t b;
    std::memcpy(&b, &f, 4);
    return b;
}

struct RotationFixture : test_support::MatrixFixture {
    RotationFixture() {
        at<float>(md::kZero) = 0.0f;
        at<float>(md::kHalf) = 0.5f;
        at<float>(md::kOne) = 1.0f;
        at<float>(md::kMinusOne) = -1.0f;
        at<float>(md::kNegativeZero) = -0.0f;
        at<float>(md::kDegreesToAngle) = 182.04444885253906f;
    }
};

}  // namespace

TEST_CASE("model rotation: the quaternion's z square multiplies the unrounded product by the stored float") {
    RotationFixture f;
    // 90 degrees: 90 * 0.5 * 182.04445 = 8192.0002, truncated to 8192, table entry 512.
    f.set_angle(8192, 0.9f, 0.95f);
    game::matrix::Quaternion q = {};
    CHECK(md::axis_angle_quaternion(&q, 0.7f, 0.7f, 2.9f, 90.0f) == &q);
    // The expected bits come from an independent model of the instruction sequence (numpy float32 and Python doubles):
    // with z squared as a float by a float, the last bits of every component would be one lower.
    CHECK(bits(q.w) == 0x3ea6c05fu);
    CHECK(bits(q.x) == 0x3e5d2a43u);
    CHECK(bits(q.y) == 0x3e5d2a43u);
    CHECK(bits(q.z) == 0x3f651058u);
    f.set_angle(8192, 0.6f, 0.8f);
    md::axis_angle_quaternion(&q, 0.1f, 2.9f, 5.5f, 90.0f);
    CHECK(bits(q.w) == 0x3e56ae0du);
    CHECK(bits(q.x) == 0x3c80ced5u);
    CHECK(bits(q.y) == 0x3ee976e2u);
    CHECK(bits(q.z) == 0x3f5d637eu);
}

TEST_CASE("model rotation: a zero angle gives w = 1 and the signed zeros of the products") {
    RotationFixture f;
    f.set_angle(0, 0.0f, 1.0f);
    game::matrix::Quaternion q = {};
    md::axis_angle_quaternion(&q, -1.0f, 2.0f, -3.0f, 0.0f);
    CHECK(bits(q.w) == 0x3F800000u);
    CHECK(bits(q.x) == 0x80000000u);   // 0.0 * -1.0
    CHECK(bits(q.y) == 0u);
    CHECK(bits(q.z) == 0x80000000u);
}

TEST_CASE("model rotation: the half angle is truncated toward zero") {
    RotationFixture f;
    // -0.1788 degrees: -0.1788 * 0.5 * 182.04445 = -16.27, truncated to -16 (table entry 0xFFF); a floor would give -17
    // (entry 0xFFE too: -17 >> 4 is -2).
    f.set_angle(-16, 0.5f, 0.75f);
    f.set_angle(-32, 0.25f, 0.125f);
    game::matrix::Quaternion q = {};
    md::axis_angle_quaternion(&q, 0.0f, 0.0f, 1.0f, -0.1788f);
    CHECK(q.w > 0.83f);   // 0.75 / sqrt(0.75^2 + 0.5^2) = 0.832; the other entry would give 0.45
    CHECK(q.w < 0.84f);
}

namespace {

// The vector the function builds before it normalises: the test normalises it the same way.
void expect_normalised(const game::Vector3& out, game::Vector3 before) {
    game::math::normalize(&before, &before);
    CHECK(bits(out.x) == bits(before.x));
    CHECK(bits(out.y) == bits(before.y));
    CHECK(bits(out.z) == bits(before.z));
}

}  // namespace

TEST_CASE("model rotation: the perpendicular takes the first of y, z, x that is not zero") {
    RotationFixture f;
    game::Vector3 out = {};
    CHECK(md::perpendicular_unit(&out, 3.0f, 4.0f, 5.0f) == &out);
    expect_normalised(out, {1.0f, -0.75f, 0.0f});
    md::perpendicular_unit(&out, 3.0f, 0.0f, 4.0f);
    expect_normalised(out, {1.0f, 0.0f, -0.75f});
    md::perpendicular_unit(&out, 3.0f, -0.0f, 4.0f);   // -0.0 compares equal to 0.0
    expect_normalised(out, {1.0f, 0.0f, -0.75f});
    // x only: the multiplier is -0.0, so the first component is a signed zero (y / x = +0 gives -0.0).
    md::perpendicular_unit(&out, 2.0f, 0.0f, 0.0f);
    expect_normalised(out, {-0.0f, 1.0f, 0.0f});
    CHECK(bits(out.x) == 0x80000000u);
    // A NaN y is not zero: it takes the first case and the NaN spreads.
    md::perpendicular_unit(&out, 3.0f, std::numeric_limits<float>::quiet_NaN(), 4.0f);
    CHECK(std::isnan(out.y));
    // Nothing nonzero: the zero vector, normalised.
    md::perpendicular_unit(&out, 0.0f, 0.0f, 0.0f);
    expect_normalised(out, {0.0f, 0.0f, 0.0f});
}

TEST_CASE("model rotation: the quotient is a double rounded to a float once") {
    RotationFixture f;
    game::Vector3 out = {};
    // x / y = 1 / 3 in a double, times -1.0, then one rounding to a float.
    md::perpendicular_unit(&out, 1.0f, 3.0f, 0.0f);
    expect_normalised(out, {1.0f, float(-(1.0 / 3.0)), 0.0f});
}
