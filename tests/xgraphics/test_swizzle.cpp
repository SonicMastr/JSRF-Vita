// Morton (Z-order) swizzle of 2D textures, as the NV2A and XGRAPHC lay them out (spec M3b §4.1, §5.1; survey §6).
// Expected offsets are worked by hand from the rule in xgraphics.h: output bits are handed out from bit 0 upward, x
// first, then y, while each dimension still has size bits left.
#include <doctest/doctest.h>
#include <xgraphics/xgraphics.h>

#include <cstdint>
#include <vector>

TEST_CASE("swizzle_offset 4x4: x takes bit 0, y bit 1, x bit 2, y bit 3") {
    // offset = x0 | y0 << 1 | x1 << 2 | y1 << 3
    const uint32_t expected[4][4] = {
        {0, 1, 4, 5},      // y = 0, x = 0..3
        {2, 3, 6, 7},      // y = 1
        {8, 9, 12, 13},    // y = 2
        {10, 11, 14, 15},  // y = 3
    };
    for (uint32_t y = 0; y < 4; ++y) {
        for (uint32_t x = 0; x < 4; ++x) {
            INFO("x " << x << " y " << y);
            CHECK(xgraphics::swizzle_offset(x, y, 4, 4) == expected[y][x]);
        }
    }
}

TEST_CASE("swizzle_offset 8x2: once y runs out of bits, x takes every remaining bit") {
    // Size bit 1: x -> bit 0, y -> bit 1. Size bits 2 and 4: only x is still wider, so x -> bits 2 and 3.
    // offset = x0 | y0 << 1 | x1 << 2 | x2 << 3
    const uint32_t expected[2][8] = {
        {0, 1, 4, 5, 8, 9, 12, 13},
        {2, 3, 6, 7, 10, 11, 14, 15},
    };
    for (uint32_t y = 0; y < 2; ++y) {
        for (uint32_t x = 0; x < 8; ++x) {
            INFO("x " << x << " y " << y);
            CHECK(xgraphics::swizzle_offset(x, y, 8, 2) == expected[y][x]);
        }
    }
}

TEST_CASE("swizzle_offset 2x8: once x runs out of bits, y takes every remaining bit") {
    // offset = x0 | y0 << 1 | y1 << 2 | y2 << 3, so row y holds offsets 2y and 2y + 1.
    for (uint32_t y = 0; y < 8; ++y) {
        INFO("y " << y);
        CHECK(xgraphics::swizzle_offset(0, y, 2, 8) == 2 * y);
        CHECK(xgraphics::swizzle_offset(1, y, 2, 8) == 2 * y + 1);
    }
}

TEST_CASE("swizzle_offset degenerate and large sizes") {
    CHECK(xgraphics::swizzle_offset(0, 0, 1, 1) == 0);
    for (uint32_t i = 0; i < 4; ++i) {
        CHECK(xgraphics::swizzle_offset(0, i, 1, 4) == i);   // one column: y alone
        CHECK(xgraphics::swizzle_offset(i, 0, 4, 1) == i);   // one row: x alone
    }
    // 1024x1024: x bit n -> output bit 2n, y bit n -> output bit 2n + 1.
    CHECK(xgraphics::swizzle_offset(1, 0, 1024, 1024) == 1);
    CHECK(xgraphics::swizzle_offset(0, 1, 1024, 1024) == 2);
    CHECK(xgraphics::swizzle_offset(512, 0, 1024, 1024) == (1u << 18));   // x bit 9
    CHECK(xgraphics::swizzle_offset(0, 512, 1024, 1024) == (1u << 19));   // y bit 9
    CHECK(xgraphics::swizzle_offset(1023, 1023, 1024, 1024) == 0xFFFFFu);
    // 1024x16: x and y bits 0-3 interleave into output bits 0-7, then x bits 4-9 take output bits 8-13.
    CHECK(xgraphics::swizzle_offset(16, 0, 1024, 16) == (1u << 8));        // x bit 4
    CHECK(xgraphics::swizzle_offset(0, 8, 1024, 16) == (1u << 7));         // y bit 3
    CHECK(xgraphics::swizzle_offset(1023, 15, 1024, 16) == 0x3FFFu);
}

TEST_CASE("swizzle_offset maps every texel of every power-of-two size from 1x1 to 1024x1024 to a distinct offset") {
    // A bijection onto [0, width * height) for all 121 size pairs, square and non-square.
    for (uint32_t w = 1; w <= 1024; w *= 2) {
        for (uint32_t h = 1; h <= 1024; h *= 2) {
            std::vector<bool> seen(size_t(w) * h, false);
            bool ok = true;
            for (uint32_t y = 0; y < h && ok; ++y) {
                for (uint32_t x = 0; x < w && ok; ++x) {
                    const uint32_t o = xgraphics::swizzle_offset(x, y, w, h);
                    ok = o < seen.size() && !seen[o];
                    if (ok) seen[o] = true;
                }
            }
            INFO(w << "x" << h);
            CHECK(ok);
        }
    }
}

TEST_CASE("unswizzle_rect moves each texel from its Morton offset to its row-major place") {
    // 4x4, one byte per texel: the swizzled byte at offset k holds k, so linear texel (x, y) must hold
    // swizzle_offset(x, y), the table of the 4x4 test above.
    uint8_t swizzled[16];
    for (uint8_t k = 0; k < 16; ++k) swizzled[k] = k;
    uint8_t linear[16] = {};
    xgraphics::unswizzle_rect(swizzled, 4, 4, 1, linear, 4);
    const uint8_t expected[16] = {0, 1, 4, 5, 2, 3, 6, 7, 8, 9, 12, 13, 10, 11, 14, 15};
    for (int i = 0; i < 16; ++i) CHECK(linear[i] == expected[i]);
}

TEST_CASE("unswizzle_rect copies whole multi-byte texels and leaves the pitch padding alone") {
    // 8x2, two bytes per texel, a 20-byte pitch (16 bytes of texels + 4 of padding). Swizzled texel k holds
    // {k, 0x80 | k}. Linear texel (x, y) holds the swizzled texel at offset (8x2 table above).
    uint8_t swizzled[32];
    for (uint8_t k = 0; k < 16; ++k) {
        swizzled[2 * k] = k;
        swizzled[2 * k + 1] = uint8_t(0x80 | k);
    }
    uint8_t linear[40];
    for (uint8_t& b : linear) b = 0xEE;
    xgraphics::unswizzle_rect(swizzled, 8, 2, 2, linear, 20);
    // Row 0: x = 5 is offset 9; row 1: x = 7 is offset 15, x = 0 is offset 2.
    CHECK(linear[5 * 2] == 9);
    CHECK(linear[5 * 2 + 1] == (0x80 | 9));
    CHECK(linear[20 + 7 * 2] == 15);
    CHECK(linear[20 + 7 * 2 + 1] == (0x80 | 15));
    CHECK(linear[20 + 0] == 2);
    for (int pad = 16; pad < 20; ++pad) {
        CHECK(linear[pad] == 0xEE);        // row 0 padding
        CHECK(linear[20 + pad] == 0xEE);   // row 1 padding
    }
}
