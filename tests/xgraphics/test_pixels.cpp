// Pixel expansion to tightly packed RGBA8 (spec M3b §4.3 Formats, §5.1). 16-bit sources are little-endian, as the
// Xbox stores them; the test arrays are uint16_t on a little-endian host (x86 and x64), so they lie in memory the same
// way. 5-bit channels widen as (v << 3) | (v >> 2) and 6-bit ones as (v << 2) | (v >> 4), so 0 -> 0 and max -> 255.
#include <doctest/doctest.h>
#include <xgraphics/xgraphics.h>

#include <cstdint>

namespace {

void check_rgba(const uint8_t* got, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    CHECK(got[0] == r);
    CHECK(got[1] == g);
    CHECK(got[2] == b);
    CHECK(got[3] == a);
}

}  // namespace

TEST_CASE("a8r8g8b8_to_rgba8 reorders B, G, R, A bytes to R, G, B, A") {
    const uint8_t src[8] = {0x10, 0x20, 0x30, 0x40, 0xFF, 0x00, 0x80, 0x01};   // two pixels, B G R A each
    uint8_t dst[8] = {};
    xgraphics::a8r8g8b8_to_rgba8(src, 2, dst);
    check_rgba(dst, 0x30, 0x20, 0x10, 0x40);
    check_rgba(dst + 4, 0x80, 0x00, 0xFF, 0x01);
}

TEST_CASE("x8r8g8b8_to_rgba8 reorders B, G, R and makes alpha opaque, whatever the X byte holds") {
    const uint8_t src[8] = {0x10, 0x20, 0x30, 0x00, 0xFF, 0x00, 0x80, 0x5A};   // two pixels, B G R X each
    uint8_t dst[8] = {};
    xgraphics::x8r8g8b8_to_rgba8(src, 2, dst);
    check_rgba(dst, 0x30, 0x20, 0x10, 0xFF);
    check_rgba(dst + 4, 0x80, 0x00, 0xFF, 0xFF);
}

TEST_CASE("x1r5g5b5_to_rgba8 widens 5-bit channels and makes alpha opaque") {
    // 0x4210: R = G = B = 16 -> (16 << 3) | (16 >> 2) = 128 | 4 = 132. Bit 15 is unused (X), so 0x8000 is black.
    const uint16_t src[6] = {0x7FFF, 0x7C00, 0x03E0, 0x001F, 0x4210, 0x8000};
    uint8_t dst[24] = {};
    xgraphics::x1r5g5b5_to_rgba8(src, 6, dst);
    check_rgba(dst + 0, 255, 255, 255, 255);
    check_rgba(dst + 4, 255, 0, 0, 255);
    check_rgba(dst + 8, 0, 255, 0, 255);
    check_rgba(dst + 12, 0, 0, 255, 255);
    check_rgba(dst + 16, 132, 132, 132, 255);
    check_rgba(dst + 20, 0, 0, 0, 255);
}

TEST_CASE("a1r5g5b5_to_rgba8 takes alpha from bit 15") {
    const uint16_t src[3] = {0x8000, 0x7FFF, 0xFC00};
    uint8_t dst[12] = {};
    xgraphics::a1r5g5b5_to_rgba8(src, 3, dst);
    check_rgba(dst + 0, 0, 0, 0, 255);
    check_rgba(dst + 4, 255, 255, 255, 0);
    check_rgba(dst + 8, 255, 0, 0, 255);
}

TEST_CASE("a4r4g4b4_to_rgba8 widens 4-bit channels, alpha included") {
    // A4R4G4B4 = bits 15-12 A, 11-8 R, 7-4 G, 3-0 B. A 4-bit channel widens as (v << 4) | v, which is v * 17: 0 -> 0,
    // 15 -> 255, as the NV2A's v / 15 is. 0x8421: A = 8 -> 136, R = 4 -> 68, G = 2 -> 34, B = 1 -> 17.
    const uint16_t src[5] = {0xFFFF, 0x0F00, 0x00F0, 0x000F, 0x8421};
    uint8_t dst[20] = {};
    xgraphics::a4r4g4b4_to_rgba8(src, 5, dst);
    check_rgba(dst + 0, 255, 255, 255, 255);
    check_rgba(dst + 4, 255, 0, 0, 0);
    check_rgba(dst + 8, 0, 255, 0, 0);
    check_rgba(dst + 12, 0, 0, 255, 0);
    check_rgba(dst + 16, 68, 34, 17, 136);
}

TEST_CASE("r5g6b5_to_rgba8 widens 5-6-5 channels") {
    // 0x8410: R = 16 -> 132, G = (0x8410 >> 5) & 63 = 32 -> (32 << 2) | (32 >> 4) = 130, B = 16 -> 132.
    // 0x0841: R = 1 -> 8, G = (0x0841 >> 5) & 63 = 2 -> 8, B = 1 -> 8.
    const uint16_t src[5] = {0xF800, 0x07E0, 0x001F, 0x8410, 0x0841};
    uint8_t dst[20] = {};
    xgraphics::r5g6b5_to_rgba8(src, 5, dst);
    check_rgba(dst + 0, 255, 0, 0, 255);
    check_rgba(dst + 4, 0, 255, 0, 255);
    check_rgba(dst + 8, 0, 0, 255, 255);
    check_rgba(dst + 12, 132, 130, 132, 255);
    check_rgba(dst + 16, 8, 8, 8, 255);
}
