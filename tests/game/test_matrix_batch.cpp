// 0x001BABA0, M9-D6 and M15-D13: batching keeps SSE rounding/payloads and the
// original per-point read/write order, including writable aliases of the matrix.
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>

#include "matrix_fixture.h"

namespace mx = game::matrix;
using test_support::MatrixFixture;

namespace {

float from_bits(uint32_t bits) {
    float result;
    std::memcpy(&result, &bits, sizeof result);
    return result;
}

uint32_t bits_of(float value) {
    uint32_t result;
    std::memcpy(&result, &value, sizeof result);
    return result;
}

mx::Matrix integer_matrix() {
    return mx::Matrix{{{1, 2, 3, 4}, {5, 6, 7, 8}, {9, 10, 11, 12}, {13, 14, 15, 16}}};
}

void check_output(xmem::GuestAddr address, const float (&expected)[4]) {
    for (unsigned lane = 0; lane < 4; ++lane)
        CHECK(bits_of(xmem::host<float>(address)[lane]) == bits_of(expected[lane]));
}

}  // namespace

TEST_CASE("matrix: batch arithmetic retains grouping, subnormals, signed zero and NaN payloads") {
    MatrixFixture f;
    constexpr auto input = MatrixFixture::kSpare;
    constexpr auto output = input + 0x100;
    struct Case {
        uint32_t xyz[3];
        uint32_t rows[4];
        uint32_t expected;
    };
    // Each matrix row repeats one coefficient across all four lanes. Expected
    // bits follow MULPS/ADDPS in 0x001BABA0, not a rearranged expression.
    const Case cases[] = {
        {{0x40400000, 0x40400000, 0x40a00000}, {0x3f800000, 0x3f800000, 0, 0x4cbebc20}, 0x4cbebc20},
        {{0x3f000000, 0, 0}, {0x00800000, 0, 0, 0}, 0x00400000},
        // Rounding the product before subtracting one distinguishes unfused math.
        {{0x3f800001, 0, 0}, {0x3f7fffff, 0, 0, 0xbf800000}, 0},
        {{0x80000000, 0x80000000, 0x80000000}, {0x3f800000, 0x3f800000, 0x3f800000, 0x80000000}, 0x80000000},
        // Invalid arithmetic creates SSE's negative indefinite; an input NaN
        // retains its sign/payload and is quieted (M15-D13).
        {{0, 0x3f800000, 0x3f800000}, {0x7f800000, 0x3f800000, 0x3f800000, 0}, 0xffc00000},
        {{0x3f800000, 0x3f800000, 0x3f800000}, {0x7fc12345, 0, 0, 0}, 0x7fc12345},
        {{0x3f800000, 0x3f800000, 0x3f800000}, {0xff812345, 0, 0, 0}, 0xffc12345},
    };
    const mx::PointBatch batch = {output, input, 16, 16};
    for (const auto& example : cases) {
        for (unsigned row = 0; row < 4; ++row)
            for (unsigned lane = 0; lane < 4; ++lane)
                f.current().m[row][lane] = from_bits(example.rows[row]);
        f.write(input, example.xyz, sizeof example.xyz);
        mx::transform_points(&batch, 1);
        for (unsigned lane = 0; lane < 4; ++lane)
            CHECK(bits_of(xmem::host<float>(output)[lane]) == example.expected);
    }
}

TEST_CASE("matrix: batch reloads a matrix row overwritten by each preceding point") {
    MatrixFixture f;
    f.current() = integer_matrix();
    constexpr auto input = MatrixFixture::kSpare;
    const mx::Vector3 point = {1, 1, 1};
    for (unsigned index = 0; index < 3; ++index) f.write(input + index * 16, &point, sizeof point);
    const mx::PointBatch batch = {MatrixFixture::kFirst, input, 0, 16};
    mx::transform_points(&batch, 3);
    // Repeatedly replacing row0 gives (28,32,36,40), (55,62,69,76), then:
    const float expected[4] = {82, 92, 102, 112};
    check_output(MatrixFixture::kFirst, expected);
    const auto original = integer_matrix();
    CHECK(std::memcmp(&f.current().m[1], &original.m[1], 3 * sizeof original.m[1]) == 0);
}

TEST_CASE("matrix: batch reads later input after preceding output writes") {
    MatrixFixture f;
    f.current() = integer_matrix();
    constexpr auto input = MatrixFixture::kSpare;
    const float points[12] = {1, 1, 1, 99, 0, 0, 0, 98, 0, 0, 0, 97};
    f.write(input, points, sizeof points);
    const mx::PointBatch batch = {input + 16, input, 16, 16};
    mx::transform_points(&batch, 2);
    const float first[4] = {28, 32, 36, 40};
    const float second[4] = {525, 622, 719, 816};
    check_output(input + 16, first);
    check_output(input + 32, second);
}

TEST_CASE("matrix: batch captures descriptor fields before overwriting the descriptor") {
    MatrixFixture f;
    f.current() = integer_matrix();
    constexpr auto input = MatrixFixture::kSpare;
    constexpr auto descriptor = input + 0x100;
    const float points[8] = {1, 1, 1, 99, 2, 1, 1, 98};
    f.write(input, points, sizeof points);
    const mx::PointBatch batch = {descriptor, input, 16, 16};
    f.write(descriptor, &batch, sizeof batch);
    mx::transform_points(xmem::host<mx::PointBatch>(descriptor), 2);
    const float first[4] = {28, 32, 36, 40};
    const float second[4] = {29, 34, 39, 44};
    check_output(descriptor, first);
    check_output(descriptor + 16, second);
}
