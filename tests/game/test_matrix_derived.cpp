// MMATRIX's look-at, inverse and Euler angles (spec M10 §4, plan Task 8). The inverse and the look-at use reciprocal
// estimates (spec M10-D1), so their results are checked within the estimates' accuracy; A/B in the game checks them
// bit for bit against the original.
#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <limits>

#include "game/x87.h"
#include "matrix_fixture.h"

namespace mx = game::matrix;
using test_support::MatrixFixture;

namespace {

const mx::Matrix kIdentity = {{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}}};
const float kNaN = std::numeric_limits<float>::quiet_NaN();

// Within `tolerance` of `want`, element by element.
void check_near(const mx::Matrix& got, const mx::Matrix& want, float tolerance) {
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            CHECK_MESSAGE(std::fabs(got.m[r][c] - want.m[r][c]) <= tolerance, "m[", r, "][", c, "] = ", got.m[r][c],
                          ", want ", want.m[r][c]);
}

mx::Matrix product(const mx::Matrix& a, const mx::Matrix& b) {
    mx::Matrix p = {};
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            for (int k = 0; k < 4; ++k) p.m[r][c] += a.m[r][k] * b.m[k][c];
    return p;
}

// The constants look_at and matrix_angles read: the sign mask, the steep limit, the gimbal limit and sign, and the
// angle scales (100 per radian here, for readable angles).
void set_constants(MatrixFixture& f) {
    f.at<uint32_t>(0x001E0EE0) = 0x80000000u;
    f.at<float>(0x001E0EF0) = 1000.0f;
    f.at<float>(0x001E0EF8) = 0.001f;
    f.at<float>(0x001C43D0) = 0.0f;
    f.at<float>(0x001E0EA0) = 100.0f;
    f.at<float>(0x001E0EA8) = 100.0f;
    f.matrix_at(MatrixFixture::kRotation) = kIdentity;
    game::x87::set_exact_hooks(nullptr);
}

}  // namespace

TEST_CASE("matrix: invert gives the affine inverse, to the reciprocal estimate's accuracy") {
    MatrixFixture f;
    const mx::Matrix m = {{{2, 0, 0, 0}, {0, 4, 1, 0}, {1, 0, 8, 0}, {1, 2, 3, 1}}};
    f.current() = m;
    mx::invert();
    check_near(product(m, f.current()), kIdentity, 4e-3f);
}

TEST_CASE("matrix: look_at moves the eye to the origin and turns the target onto +Z") {
    MatrixFixture f;
    set_constants(f);
    f.current() = kIdentity;
    const game::Vector3 eye = {1, 2, 3}, target = {1, 2, 13};   // straight ahead along +Z
    mx::look_at(&eye, &target, 0);
    mx::Matrix want = kIdentity;
    want.m[3][0] = -1;
    want.m[3][1] = -2;
    want.m[3][2] = -3;
    check_near(f.current(), want, 2e-3f);
    CHECK(f.at<float>(0x00264BE8) == 10.0f);    // dz kept for later
    CHECK(f.at<float>(0x00264BEC) == 100.0f);   // and its square

    // Looking straight up (dx = dz = 0): the steep case, a quarter turn about X.
    f.current() = kIdentity;
    const game::Vector3 up = {1, 7, 3};
    mx::look_at(&eye, &up, 0);
    CHECK(std::fabs(f.current().m[1][2] - 1.0f) < 2e-3f);
    CHECK(std::fabs(f.current().m[2][1] + 1.0f) < 2e-3f);

    // A NaN rsqrt is not above the steep limit (COMISS; JA not taken): the normal case, whose horizontal length
    // (0x00264BE4) is the reciprocal of rsqrt(dx^2 + dz^2), NaN here; the steep case would store a finite one.
    f.current() = kIdentity;
    const game::Vector3 nan_target = {kNaN, 2, 13};
    mx::look_at(&eye, &nan_target, 0);
    CHECK(std::isnan(f.at<float>(0x00264BE4)));
}

TEST_CASE("matrix: look_at's roll rotates about Z by the table's angle") {
    MatrixFixture f;
    set_constants(f);
    f.set_angle(0x4000, 1.0f, 0.0f);   // a quarter turn: sin 1, cos 0
    f.current() = kIdentity;
    const game::Vector3 eye = {0, 0, 0}, target = {0, 0, 10};
    mx::look_at(&eye, &target, 0x4000);
    CHECK(std::fabs(f.current().m[0][1] + 1.0f) < 2e-3f);   // [cos -sin 0 / sin cos 0 / 0 0 1]
    CHECK(std::fabs(f.current().m[1][0] - 1.0f) < 2e-3f);
}

TEST_CASE("matrix: matrix_angles reads X, Y and Z angles off the rotation, and handles gimbal lock") {
    MatrixFixture f;
    set_constants(f);
    int32_t angles[3] = {9, 9, 9};
    f.current() = kIdentity;
    mx::matrix_angles(angles, 0);
    CHECK(angles[0] == 0);
    CHECK(angles[1] == 0);
    CHECK(angles[2] == 0);

    mx::Matrix z = kIdentity;   // m01 = 1, m00 = 0: atan2(1, 0) * 100 = 157
    z.m[0][0] = 0;
    z.m[0][1] = 1;
    z.m[1][0] = -1;
    z.m[1][1] = 0;
    f.current() = z;
    mx::matrix_angles(angles, 0);
    CHECK(angles[2] == 157);
    CHECK(f.at<int32_t>(0x00264BB4) == 157);   // the last angle function's result dword

    mx::Matrix gimbal = {{{0, 0, 1, 0}, {0.5f, 1, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 1}}};   // |m00| + |m01| = 0
    f.current() = gimbal;
    mx::matrix_angles(angles, 0);
    CHECK(angles[0] == -46);   // m02 = 1 is not below 0: atan2(-0.5, 1) * 100 = -46.4
    CHECK(angles[1] == -0x4000);
    CHECK(angles[2] == 0);
    gimbal.m[0][2] = -1;
    f.current() = gimbal;
    mx::matrix_angles(angles, 0);
    CHECK(angles[0] == 46);    // atan2(0.5, 1)
    CHECK(angles[1] == 0x4000);

    // Unordered: a NaN |m00| + |m01| is gimbal lock (FCOMP sets C0; JNE taken), and a NaN m02 is not below the
    // constant, so it takes the -m10 case.
    gimbal.m[0][0] = kNaN;
    f.current() = gimbal;
    mx::matrix_angles(angles, 0);
    CHECK(angles[0] == 46);
    CHECK(angles[1] == 0x4000);
    CHECK(angles[2] == 0);
    gimbal.m[0][0] = 0;
    gimbal.m[0][2] = kNaN;
    f.current() = gimbal;
    mx::matrix_angles(angles, 0);
    CHECK(angles[0] == -46);
    CHECK(angles[1] == -0x4000);
}
