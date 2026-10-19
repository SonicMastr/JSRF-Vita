// MMATRIX's translations, scales and transforms (spec M9 §4, plan Task 8). Lane 0 of the test matrix is chosen so the
// original's grouping of the additions matters: with row3 = 1e8 (whose float neighbours are 8 apart), the original's
// (3 * 1 + 1e8) + (3 * 1 + z * 0) rounds to 1e8, while (3 + 3) + 1e8 would round to 1e8 + 8. The other lanes hold
// small integers, exact under any grouping, so they check which rows go where.
#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <cstring>

#include "matrix_fixture.h"

namespace mx = game::matrix;
using test_support::MatrixFixture;
using test_support::same_bits;

namespace {

constexpr float k1e8 = 100000000.0f;

// Rows: row0 = (1, 2, 0, 0), row1 = (1, 0, 3, 0), row2 = (0, 1, 1, 0), row3 = (1e8, 10, 20, 1).
mx::Matrix test_matrix() {
    return mx::Matrix{{{1, 2, 0, 0}, {1, 0, 3, 0}, {0, 1, 1, 0}, {k1e8, 10, 20, 1}}};
}

void check_row(const mx::Matrix& m, int r, float a, float b, float c, float d) {
    CHECK(m.m[r][0] == a);
    CHECK(m.m[r][1] == b);
    CHECK(m.m[r][2] == c);
    CHECK(m.m[r][3] == d);
}

}  // namespace

TEST_CASE("matrix: translate replaces row 3 with (x*row0 + row3) + (y*row1 + z*row2)") {
    MatrixFixture f;
    f.current() = test_matrix();
    mx::translate(3, 3, 5);
    // Lane 0: (3 + 1e8) + (3 + 0) = 1e8; lane 1: (6 + 10) + (0 + 5) = 21; lane 2: (0 + 20) + (9 + 5) = 34; lane 3: 1.
    check_row(f.current(), 3, k1e8, 21, 34, 1);
    check_row(f.current(), 0, 1, 2, 0, 0);   // rows 0-2 are untouched

    f.current() = test_matrix();
    const mx::Vector3 v = {3, 3, 5};
    mx::translate_by(&v);
    check_row(f.current(), 3, k1e8, 21, 34, 1);
}

TEST_CASE("matrix: translate_back_by subtracts as (row3 - x*row0) - (y*row1 + z*row2)") {
    MatrixFixture f;
    f.current() = test_matrix();
    const mx::Vector3 v = {3, 3, 5};
    mx::translate_back_by(&v);
    // Lane 0: (1e8 - 3) - (3 + 0) = 1e8 (each step rounds back), where 1e8 - 6 would give 99999992.
    // Lane 1: (10 - 6) - (0 + 5) = -1; lane 2: (20 - 0) - (9 + 5) = 6; lane 3: 1.
    check_row(f.current(), 3, k1e8, -1, 6, 1);
}

TEST_CASE("matrix: translate_x, _y and _z add s times one row to row 3") {
    MatrixFixture f;
    f.current() = test_matrix();
    mx::translate_x(2);   // 2 * row0 + row3
    check_row(f.current(), 3, k1e8, 14, 20, 1);
    f.current() = test_matrix();
    mx::translate_y(2);   // 2 * row1 + row3
    check_row(f.current(), 3, k1e8, 10, 26, 1);
    f.current() = test_matrix();
    mx::translate_z(2);   // 2 * row2 + row3
    check_row(f.current(), 3, k1e8, 12, 22, 1);
}

TEST_CASE("matrix: scale multiplies rows 0, 1 and 2 and leaves row 3") {
    MatrixFixture f;
    f.current() = test_matrix();
    mx::scale(2, 3, 0.5f);
    check_row(f.current(), 0, 2, 4, 0, 0);
    check_row(f.current(), 1, 3, 0, 9, 0);
    check_row(f.current(), 2, 0, 0.5f, 0.5f, 0);
    check_row(f.current(), 3, k1e8, 10, 20, 1);

    f.current() = test_matrix();
    const mx::Vector3 v = {2, 3, 0.5f};
    mx::scale_by(&v);
    check_row(f.current(), 1, 3, 0, 9, 0);

    f.current() = test_matrix();
    mx::scale_uniform(-1);
    check_row(f.current(), 0, -1, -2, -0.0f, -0.0f);
    check_row(f.current(), 2, -0.0f, -1, -1, -0.0f);
    check_row(f.current(), 3, k1e8, 10, 20, 1);
    CHECK(std::signbit(f.current().m[0][2]));   // 0 * -1 is -0, as MULPS gives

    f.current() = test_matrix();
    mx::scale_x(4);
    check_row(f.current(), 0, 4, 8, 0, 0);
    check_row(f.current(), 1, 1, 0, 3, 0);
    mx::scale_y(4);
    check_row(f.current(), 1, 4, 0, 12, 0);
    mx::scale_z(4);
    check_row(f.current(), 2, 0, 4, 4, 0);
}

TEST_CASE("matrix: transform_point is the translation's sum, or row 3 for a null point") {
    MatrixFixture f;
    f.current() = test_matrix();
    const mx::Vector3 in = {3, 3, 5};
    mx::Vector3 out = {};
    mx::transform_point(&out, &in);
    CHECK(out.x == k1e8);
    CHECK(out.y == 21);
    CHECK(out.z == 34);
    mx::transform_point(&out, nullptr);
    CHECK(out.x == k1e8);
    CHECK(out.y == 10);
    CHECK(out.z == 20);
    // The same vector in and out: all of it is read first.
    mx::Vector3 both = {3, 3, 5};
    mx::transform_point(&both, &both);
    CHECK(both.y == 21);
    CHECK(both.z == 34);
    CHECK(same_bits(f.current(), test_matrix()));   // the matrix is only read
}

TEST_CASE("matrix: transform_vector groups (x*row0 + y*row1) + z*row2 and ignores row 3") {
    MatrixFixture f;
    f.current() = test_matrix();
    const mx::Vector3 in = {3, 3, 5};
    mx::Vector3 out = {};
    mx::transform_vector(&out, &in);
    CHECK(out.x == 6);    // (3 + 3) + 0
    CHECK(out.y == 11);   // (6 + 0) + 5
    CHECK(out.z == 14);   // (0 + 9) + 5

    // Lane 0 with row0 = 1e8 and rows 1, 2 = 3: (1e8 + 3) + 3 = 1e8, where 1e8 + (3 + 3) would give 1e8 + 8.
    f.current() = mx::Matrix{{{k1e8, 0, 0, 0}, {3, 0, 0, 0}, {3, 0, 0, 0}, {0, 0, 0, 0}}};
    const mx::Vector3 ones = {1, 1, 1};
    mx::transform_vector(&out, &ones);
    CHECK(out.x == k1e8);
}

namespace {
float from_bits(uint32_t bits) {
    float f;
    std::memcpy(&f, &bits, sizeof f);
    return f;
}
uint32_t bits_of(float f) {
    uint32_t bits;
    std::memcpy(&bits, &f, sizeof bits);
    return bits;
}
}  // namespace

// 0x001BAC00 computes MULPS splat(x), row0 (y and z likewise), ADDPS x*row0, y*row1 and ADDPS xy, z*row2. When both
// operands of one of them are NaN, SSE returns the first one's (Intel SDM vol. 1, 4.8.3.7). dogenzaka_stage.txt meets
// that at frame 11,459, a NaN vector of one sign through a NaN matrix of the other; MSVC had compiled the products as
// MULPS row, splat(x) and the last sum as ADDPS z*row2, xy, which gave the other NaN
// (notes/2026-10-18-recomp-table-coverage.md, "The stage route").
TEST_CASE("matrix: transform_vector keeps SSE's NaN priority, the first operand's NaN before the second's") {
    MatrixFixture f;
    const float positive_nan = from_bits(0x7FC00000u);   // the vector's
    const float negative_nan = from_bits(0xFFC00000u);   // the matrix's: FP indefinite
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) f.current().m[r][c] = negative_nan;
    const mx::Vector3 nan_in = {positive_nan, positive_nan, positive_nan};
    mx::Vector3 out = {};
    mx::transform_vector(&out, &nan_in);
    // x * row0 is x's NaN, and each sum keeps its first operand's.
    CHECK(bits_of(out.x) == 0x7FC00000u);
    CHECK(bits_of(out.y) == 0x7FC00000u);
    CHECK(bits_of(out.z) == 0x7FC00000u);

    // A finite vector: x * row0 is row0's NaN (positive), z * row2 is row2's (negative), and xy + z * row2 keeps xy's.
    f.current() = mx::Matrix{{{positive_nan, positive_nan, positive_nan, 0},
                              {1, 1, 1, 0},
                              {negative_nan, negative_nan, negative_nan, 0},
                              {0, 0, 0, 0}}};
    const mx::Vector3 ones = {1, 1, 1};
    mx::transform_vector(&out, &ones);
    CHECK(bits_of(out.x) == 0x7FC00000u);
    CHECK(bits_of(out.y) == 0x7FC00000u);
    CHECK(bits_of(out.z) == 0x7FC00000u);
}

TEST_CASE("matrix: transform_points writes four floats per point at the batch's strides") {
    MatrixFixture f;
    f.current() = test_matrix();
    f.current().m[1][3] = 2;   // so w is (x*0 + 1) + (y*2 + z*0)
    const xmem::GuestAddr in = MatrixFixture::kSpare;           // two points, 16 bytes apart
    const xmem::GuestAddr out = MatrixFixture::kSpare + 0x100;  // two outputs, 32 bytes apart
    const mx::Vector3 a = {3, 3, 5}, b = {1, 0, 0};
    f.write(in, &a, sizeof a);
    f.write(in + 16, &b, sizeof b);
    const mx::PointBatch batch = {out, in, 32, 16};
    mx::transform_points(&batch, 2);
    const float* first = xmem::host<float>(out);
    CHECK(first[0] == k1e8);
    CHECK(first[1] == 21);
    CHECK(first[2] == 34);
    CHECK(first[3] == 7);   // (0 + 1) + (6 + 0)
    const float* second = xmem::host<float>(out + 32);
    CHECK(second[0] == k1e8);   // 1 + 1e8
    CHECK(second[1] == 12);     // (2 + 10) + (0 + 0)
    CHECK(second[2] == 20);
    CHECK(second[3] == 1);
    CHECK(xmem::host<float>(out + 16)[0] == 0.0f);   // nothing between the strides
}
