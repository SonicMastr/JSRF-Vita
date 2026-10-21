// The blend of two sets of 16-bit angles (0x0005D3B0), on guest memory holding the constants 0.0 and 1.0 it compares
// with. The expected values are worked by hand from the instruction sequence.
#include <doctest/doctest.h>

#include <cstdint>
#include <limits>

#include "guest_memory.h"
#include "model/model.h"

namespace md = game::model;

namespace {

struct EulerFixture : test_support::GuestMemory {
    EulerFixture() : GuestMemory(0x001C4000, 0x001C5000) {
        at<float>(md::kZero) = 0.0f;
        at<float>(md::kOne) = 1.0f;
    }
    // Blends and returns the three outputs.
    static void blend(md::Euler16 from, md::Euler16 to, float t, uint32_t shortest, int32_t out[3]) {
        out[0] = out[1] = out[2] = 0x7EADBEEF;
        md::blend_euler16(&to, &from, out, t, shortest);
    }
};

}  // namespace

TEST_CASE("model euler: t of exactly 0 and 1 give the ends, sign-extended, without arithmetic") {
    EulerFixture f;
    int32_t out[3];
    f.blend({100, -200, -300}, {-5, 6, -7}, 0.0f, 0, out);
    CHECK(out[0] == 100);
    CHECK(out[1] == -200);
    CHECK(out[2] == -300);
    f.blend({100, -200, -300}, {-5, 6, -7}, -0.0f, 1, out);   // -0.0 compares equal to 0.0
    CHECK(out[0] == 100);
    f.blend({100, -200, -300}, {-5, 6, -7}, 1.0f, 1, out);
    CHECK(out[0] == -5);
    CHECK(out[1] == 6);
    CHECK(out[2] == -7);
}

TEST_CASE("model euler: between the ends each angle moves by the truncated step, from the start") {
    EulerFixture f;
    int32_t out[3];
    f.blend({0, 0, 0}, {10, -11, 12}, 0.5f, 0, out);
    CHECK(out[0] == 5);
    CHECK(out[1] == -5);   // -5.5 truncated toward zero
    CHECK(out[2] == 6);
    f.blend({1000, -1000, 7}, {-5, 0, 7}, 0.5f, 0, out);   // dx = -1005 -> -502; dy = 1000 -> 500; dz = 0
    CHECK(out[0] == 1000 - 502);
    CHECK(out[1] == -1000 + 500);
    CHECK(out[2] == 7);
    // The difference is the short way round 16 bits: 4096 to -4096 is +57344 -> -8192 in 16 bits.
    f.blend({-4096, 0, 0}, {4096, 0, 0}, 0.25f, 0, out);   // 8192 * 0.25 = 2048
    CHECK(out[0] == -4096 + 2048);
}

TEST_CASE("model euler: only the low word of the step is kept, as a signed value") {
    EulerFixture f;
    int32_t out[3];
    // 20000 * 3 = 60000, whose low word is 60000 - 65536 = -5536.
    f.blend({1000, 0, 0}, {21000, 0, 0}, 3.0f, 0, out);
    CHECK(out[0] == 1000 - 5536);
    // A NaN t is not 0 or 1; the product is NaN, which _ftol turns into 0x8000000000000000, whose low word is 0.
    f.blend({-9, 9, 5}, {1, 2, 3}, std::numeric_limits<float>::quiet_NaN(), 0, out);
    CHECK(out[0] == -9);
    CHECK(out[1] == 9);
    CHECK(out[2] == 5);
}

TEST_CASE("model euler: with the shortest flag the half-turn differences win when their sum is smaller") {
    EulerFixture f;
    int32_t out[3];
    // Direct: 24576 each, sum 73728. Half-turn: x -8192, y +8192 (-0x8000 - qy - py, not qy - 0x8000 - py), z -8192:
    // sum 24576. Half way: -4096, +4096, -4096.
    f.blend({0, 0, 0}, {0x6000, 0x6000, 0x6000}, 0.5f, 1, out);
    CHECK(out[0] == -4096);
    CHECK(out[1] == 4096);
    CHECK(out[2] == -4096);
    f.blend({0, 0, 0}, {0x6000, 0x6000, 0x6000}, 0.5f, 0, out);   // flag 0: direct
    CHECK(out[0] == 12288);
    CHECK(out[1] == 12288);
    CHECK(out[2] == 12288);
    // Equal sums keep the direct differences (JA: strictly larger): 0x4000 each is 49152 both ways.
    f.blend({0, 0, 0}, {0x4000, 0x4000, 0x4000}, 0.5f, 1, out);
    CHECK(out[0] == 8192);
    CHECK(out[1] == 8192);
    CHECK(out[2] == 8192);
    // Any non-zero flag dword counts.
    f.blend({0, 0, 0}, {0x6000, 0x6000, 0x6000}, 0.5f, 0x100, out);
    CHECK(out[0] == -4096);
}

TEST_CASE("model euler: an absolute value of -32768 is 32768") {
    EulerFixture f;
    int32_t out[3];
    // x: direct -32768 (|x| = 32768), wrapped: qx - 0x8000 - px = 0x8000 - 0x8000 - 0 = 0. Other axes zero.
    f.blend({0, 0, 0}, {-32768, 0, 0}, 0.5f, 1, out);
    // direct sum 32768 + 0 + 0 against the wrapped x 0, y (-0x8000 - 0 - 0 = -32768 -> 32768) and z (0 - 0x8000 = -32768): 65536.
    // The direct is smaller: -32768 * 0.5 = -16384.
    CHECK(out[0] == -16384);
    CHECK(out[1] == 0);
    CHECK(out[2] == 0);
}
