// MMATRIX's rotations and matrix products (spec M9 §4, plan Task 9). The angle table entries are the test's own
// dyadic (sin, cos) pairs, such as (0.5, 0.75): not a real rotation, but every product and sum is then exact, so the
// expected values check which rows combine with which signs; the grouping of the sums is checked against the original
// by A/B in the game.
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>

#include "matrix_fixture.h"

namespace mx = game::matrix;
using test_support::MatrixFixture;
using test_support::numbered_matrix;
using test_support::same_bits;

namespace {

// Rows with small values: row0 = (1, 2, 3, 4), row1 = (8, 4, 0, -4), row2 = (-2, 6, 1, 0), row3 = (5, 5, 5, 1).
mx::Matrix test_matrix() {
    return mx::Matrix{{{1, 2, 3, 4}, {8, 4, 0, -4}, {-2, 6, 1, 0}, {5, 5, 5, 1}}};
}

void check_row(const mx::Matrix& m, int r, float a, float b, float c, float d) {
    CHECK(m.m[r][0] == a);
    CHECK(m.m[r][1] == b);
    CHECK(m.m[r][2] == c);
    CHECK(m.m[r][3] == d);
}

uint32_t bits(float f) {
    uint32_t b;
    std::memcpy(&b, &f, 4);
    return b;
}

constexpr int32_t kAngle = 0x10;   // table entry 1

}  // namespace

TEST_CASE("matrix: rotate_x, _y and _z combine two rows with the angle's sin and cos") {
    MatrixFixture f;
    f.set_angle(kAngle, 0.5f, 0.75f);
    f.current() = test_matrix();
    mx::rotate_x(kAngle);
    // row1 = 0.75*row1 + 0.5*row2, row2 = 0.75*row2 - 0.5*row1.
    check_row(f.current(), 1, 5, 6, 0.5f, -3);
    check_row(f.current(), 2, -5.5f, 2.5f, 0.75f, 2);
    check_row(f.current(), 0, 1, 2, 3, 4);
    check_row(f.current(), 3, 5, 5, 5, 1);

    f.current() = test_matrix();
    mx::rotate_y(kAngle);
    // row0 = 0.75*row0 - 0.5*row2, row2 = 0.75*row2 + 0.5*row0.
    check_row(f.current(), 0, 1.75f, -1.5f, 1.75f, 3);
    check_row(f.current(), 2, -1, 5.5f, 2.25f, 2);
    check_row(f.current(), 1, 8, 4, 0, -4);

    f.current() = test_matrix();
    mx::rotate_z(kAngle);
    // row0 = 0.75*row0 + 0.5*row1, row1 = 0.75*row1 - 0.5*row0.
    check_row(f.current(), 0, 4.75f, 3.5f, 2.25f, 1);
    check_row(f.current(), 1, 5.5f, 2, -1.5f, -5);
    check_row(f.current(), 2, -2, 6, 1, 0);
}

TEST_CASE("matrix: an angle of 0 rotates nothing, and the table index is (angle >> 4) & 0xFFF") {
    MatrixFixture f;
    f.set_angle(0, 0.5f, 0.75f);   // entry 0 holds values, but angle 0 returns before reading it
    f.current() = test_matrix();
    mx::rotate_x(0);
    mx::rotate_y(0);
    mx::rotate_z(0);
    CHECK(same_bits(f.current(), test_matrix()));

    // A negative angle: SAR keeps the sign bits, the mask drops them, so -16 selects entry 0xFFF.
    f.set_angle(-16, 0.5f, 0.75f);
    mx::rotate_z(-16);
    check_row(f.current(), 0, 4.75f, 3.5f, 2.25f, 1);
    // Bits 0-3 and 16 and up do not select: 0x12345 selects entry 0x234.
    f.current() = test_matrix();
    f.set_angle(0x2340, 0.5f, 0.75f);
    mx::rotate_z(0x12345);
    check_row(f.current(), 0, 4.75f, 3.5f, 2.25f, 1);
}

TEST_CASE("matrix: rotate_xyz rotates about Z, then Y, then X") {
    MatrixFixture f;
    f.set_angle(0x10, 0.5f, 0.75f);
    f.set_angle(0x20, 0.25f, 0.5f);
    f.set_angle(0x30, 0.125f, 1.0f);
    f.current() = test_matrix();
    mx::rotate_z(0x30);
    mx::rotate_y(0x20);
    mx::rotate_x(0x10);
    const mx::Matrix want = f.current();
    f.current() = test_matrix();
    const int32_t angles[3] = {0x10, 0x20, 0x30};
    mx::rotate_xyz(angles);
    CHECK(same_bits(f.current(), want));
}

TEST_CASE("matrix: rotate_axis builds the rotation in the scratch matrix and applies it to rows 0-2") {
    MatrixFixture f;
    f.set_angle(kAngle, 0.5f, 0.75f);
    f.current() = test_matrix();
    const mx::AxisAngle axis = {0, 0, 1, kAngle};
    mx::rotate_axis(&axis);
    // About Z with K = (1, 1, 1, 1): t = (1 - 0.75) * v, so a00 = a11 = 0.75, a01 = 0.5, a10 = -0.5, a22 = 0.25 + 0.75,
    // and the rest 0: the same rows as rotate_z.
    check_row(f.current(), 0, 4.75f, 3.5f, 2.25f, 1);
    check_row(f.current(), 1, 5.5f, 2, -1.5f, -5);
    check_row(f.current(), 2, -2, 6, 1, 0);
    check_row(f.current(), 3, 5, 5, 5, 1);
    // The cosine is kept at 0x00264BD8, and the scratch matrix holds the outer product and sin * v, all four lanes:
    // the fourth lane of v is the angle's bits read as a float (0x10, a denormal), so sin * v.w has the bits 0x8.
    CHECK(f.at<float>(0x00264BD8) == 0.75f);
    const mx::Matrix& scratch = f.matrix_at(MatrixFixture::kBlock);
    check_row(scratch, 2, 0, 0, 0.25f, scratch.m[2][3]);
    CHECK(scratch.m[3][2] == 0.5f);
    CHECK(bits(scratch.m[3][3]) == 0x00000008u);
}

TEST_CASE("matrix: rotate_quaternion writes the 3x3 rotation into the scratch matrix and applies it to rows 0-2") {
    MatrixFixture f;
    f.matrix_at(MatrixFixture::kBlock) = numbered_matrix();   // what the scratch matrix held before
    f.current() = test_matrix();
    const mx::Quaternion q = {0.5f, 0, 0, 0.5f};   // w = z = 0.5 (not unit length: every value stays exact)
    mx::rotate_quaternion(&q);
    // zz = 0.5, zw = 0.5: s00 = s11 = 0.5, s22 = 1, s01 = -0.5, s10 = 0.5, the rest 0.
    const mx::Matrix& s = f.matrix_at(MatrixFixture::kBlock);
    check_row(s, 0, 0.5f, -0.5f, 0, numbered_matrix().m[0][3]);   // lane 3 of the scratch rows is left alone
    check_row(s, 1, 0.5f, 0.5f, 0, numbered_matrix().m[1][3]);
    check_row(s, 2, 0, 0, 1, numbered_matrix().m[2][3]);
    CHECK(std::memcmp(s.m[3], numbered_matrix().m[3], 16) == 0);   // and row 3 too
    // row0 = 0.5*row0 - 0.5*row1, row1 = 0.5*row0 + 0.5*row1, row2 = row2.
    check_row(f.current(), 0, -3.5f, -1, 1.5f, 4);
    check_row(f.current(), 1, 4.5f, 3, 1.5f, 0);
    check_row(f.current(), 2, -2, 6, 1, 0);
    check_row(f.current(), 3, 5, 5, 5, 1);
}

TEST_CASE("matrix: multiply_left is m * current, affine: rows 0-2 of m use current rows 0-2, row 3 all four") {
    MatrixFixture f;
    f.current() = test_matrix();
    const mx::Matrix m = {{{1, 0, 0, 9}, {0, 2, 1, 9}, {1, 1, 1, 9}, {1, 0, 0, 2}}};   // the 9s are ignored
    mx::multiply_left(&m);
    check_row(f.current(), 0, 1, 2, 3, 4);                      // row0
    check_row(f.current(), 1, 14, 14, 1, -8);                   // 2*row1 + row2
    check_row(f.current(), 2, 7, 12, 4, 0);                     // row0 + row1 + row2
    check_row(f.current(), 3, 11, 12, 13, 6);                   // row0 + 2*row3
}

TEST_CASE("matrix: multiply_right is current * m, affine the same way") {
    MatrixFixture f;
    f.current() = mx::Matrix{{{1, 0, 0, 9}, {0, 2, 1, 9}, {1, 1, 1, 9}, {1, 0, 0, 2}}};
    const mx::Matrix m = test_matrix();
    mx::multiply_right(&m);
    check_row(f.current(), 0, 1, 2, 3, 4);                      // m.row0
    check_row(f.current(), 1, 14, 14, 1, -8);                   // 2*m.row1 + m.row2
    check_row(f.current(), 2, 7, 12, 4, 0);                     // m.row0 + m.row1 + m.row2
    check_row(f.current(), 3, 11, 12, 13, 6);                   // m.row0 + 2*m.row3
}

// 0x001BAE90 reads `right` with MOVUPS, so a caller's matrix may lie at any address. On ARMv7 a float load (VLDR) of
// an address that is not a multiple of 4 faults whatever SCTLR.A says; this one is 2 past a multiple of 4. The PC reads
// it either way, so the test fails only where the alignment matters: the portable check's armv7-qemu pass, whose
// qemu-arm enforces VLDR's alignment as the Cortex-A9 does.
TEST_CASE("matrix: multiply_right reads its matrix at any alignment, as MOVUPS does") {
    MatrixFixture f;
    f.current() = mx::Matrix{{{1, 0, 0, 9}, {0, 2, 1, 9}, {1, 1, 1, 9}, {1, 0, 0, 2}}};
    const xmem::GuestAddr unaligned = MatrixFixture::kSpare + 2;
    const mx::Matrix m = test_matrix();
    f.write(unaligned, &m, sizeof m);
    mx::multiply_right(xmem::host<mx::Matrix>(unaligned));
    check_row(f.current(), 0, 1, 2, 3, 4);
    check_row(f.current(), 1, 14, 14, 1, -8);
    check_row(f.current(), 2, 7, 12, 4, 0);
    check_row(f.current(), 3, 11, 12, 13, 6);
}

TEST_CASE("matrix: rotate_axis about a general axis uses every coefficient with its sign") {
    MatrixFixture f;
    f.set_angle(kAngle, 0.5f, 0.75f);
    f.current() = test_matrix();
    const mx::AxisAngle axis = {1, 2, 2, kAngle};
    mx::rotate_axis(&axis);
    // t = 0.25 * v and sin * v = (0.5, 1, 1): a = {{1, 1.5, -0.5}, {-0.5, 1.75, 1.5}, {1.5, 0.5, 1.75}}.
    check_row(f.current(), 0, 14, 5, 2.5f, -2);      // (1*row0 + 1.5*row1) - 0.5*row2
    check_row(f.current(), 1, 10.5f, 15, 0, -9);     // (-0.5*row0 + 1.75*row1) + 1.5*row2
    check_row(f.current(), 2, 2, 15.5f, 6.25f, 4);   // (1.5*row0 + 0.5*row1) + 1.75*row2
}

TEST_CASE("matrix: rotate_quaternion uses every product with its sign") {
    MatrixFixture f;
    f.current() = test_matrix();
    const mx::Quaternion q = {0.5f, 0.5f, 0.25f, 0.125f};   // w, x, y, z: every s_ij differs
    mx::rotate_quaternion(&q);
    const mx::Matrix& s = f.matrix_at(MatrixFixture::kBlock);
    // xx = 0.5, yy = 0.125, zz = 0.03125; xy = 0.25, zw = 0.125, zx = 0.125, yw = 0.25, yz = 0.0625, xw = 0.5.
    CHECK(s.m[0][0] == 0.84375f);
    CHECK(s.m[0][1] == 0.125f);
    CHECK(s.m[0][2] == 0.375f);
    CHECK(s.m[1][0] == 0.375f);
    CHECK(s.m[1][1] == 0.46875f);
    CHECK(s.m[1][2] == -0.4375f);
    CHECK(s.m[2][0] == -0.125f);
    CHECK(s.m[2][1] == 0.5625f);
    CHECK(s.m[2][2] == 0.375f);
    check_row(f.current(), 0, 1.09375f, 4.4375f, 2.90625f, 2.875f);
    check_row(f.current(), 1, 5, 0, 0.6875f, -0.375f);
    check_row(f.current(), 2, 3.625f, 4.25f, 0, -2.75f);
}

TEST_CASE("matrix: the products group (a0*c0 + a1*c1) + a2*c2, and row 3 as (a0*c0 + a1*c1) + (a2*c2 + a3*c3)") {
    // Lane 0 of the current rows is (1e8, 3, 3, 3), whose float neighbours near 1e8 are 8 apart: the original's
    // grouping of rows 0-2 gives (1e8 + 3) + 3 = 1e8, of row 3 (1e8 + 3) + (3 + 3) = 1e8 + 8; a left-to-right sum
    // would give the other answer in each case.
    MatrixFixture f;
    const mx::Matrix c = {{{1e8f, 0, 0, 0}, {3, 0, 0, 0}, {3, 0, 0, 0}, {3, 0, 0, 0}}};
    const mx::Matrix ones = {{{1, 1, 1, 0}, {1, 1, 1, 0}, {1, 1, 1, 0}, {1, 1, 1, 1}}};
    f.current() = c;
    mx::multiply_left(&ones);
    CHECK(f.current().m[0][0] == 1e8f);
    CHECK(f.current().m[3][0] == 100000008.0f);

    f.current() = ones;
    mx::multiply_right(&c);
    CHECK(f.current().m[0][0] == 1e8f);
    CHECK(f.current().m[3][0] == 100000008.0f);
}
