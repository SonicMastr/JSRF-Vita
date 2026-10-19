// Pixel expansion to RGBA8 (spec M3b §4.3 Formats). Channel layouts are the D3DFMT ones: X1R5G5B5 / A1R5G5B5 =
// bit 15 X/A, 14-10 R, 9-5 G, 4-0 B; R5G6B5 = 15-11 R, 10-5 G, 4-0 B; A4R4G4B4 = 15-12 A, 11-8 R, 7-4 G, 3-0 B;
// A8R8G8B8 = bytes B, G, R, A in memory.
#include "xgraphics/xgraphics.h"

namespace xgraphics {
namespace {

// Widening by bit replication: the top bits repeat into the new low bits, so 0 stays 0 and the maximum becomes 255.
uint8_t widen5(uint32_t v) { return uint8_t((v << 3) | (v >> 2)); }
uint8_t widen6(uint32_t v) { return uint8_t((v << 2) | (v >> 4)); }
uint8_t widen4(uint32_t v) { return uint8_t((v << 4) | v); }   // v * 17, the NV2A's v / 15 on 8 bits

// One little-endian 16-bit pixel. Read byte by byte: the source has no alignment guarantee.
uint32_t pixel16(const uint8_t* p) { return uint32_t(p[0]) | (uint32_t(p[1]) << 8); }

void put(uint8_t* dst, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    dst[0] = r;
    dst[1] = g;
    dst[2] = b;
    dst[3] = a;
}

}  // namespace

void a8r8g8b8_to_rgba8(const void* src, uint32_t pixel_count, uint8_t* dst) {
    const auto* s = static_cast<const uint8_t*>(src);
    for (uint32_t i = 0; i < pixel_count; ++i, s += 4, dst += 4) put(dst, s[2], s[1], s[0], s[3]);
}

void x8r8g8b8_to_rgba8(const void* src, uint32_t pixel_count, uint8_t* dst) {
    const auto* s = static_cast<const uint8_t*>(src);
    for (uint32_t i = 0; i < pixel_count; ++i, s += 4, dst += 4) put(dst, s[2], s[1], s[0], 255);
}

void x1r5g5b5_to_rgba8(const void* src, uint32_t pixel_count, uint8_t* dst) {
    const auto* s = static_cast<const uint8_t*>(src);
    for (uint32_t i = 0; i < pixel_count; ++i, s += 2, dst += 4) {
        const uint32_t v = pixel16(s);
        put(dst, widen5((v >> 10) & 31), widen5((v >> 5) & 31), widen5(v & 31), 255);
    }
}

void a1r5g5b5_to_rgba8(const void* src, uint32_t pixel_count, uint8_t* dst) {
    const auto* s = static_cast<const uint8_t*>(src);
    for (uint32_t i = 0; i < pixel_count; ++i, s += 2, dst += 4) {
        const uint32_t v = pixel16(s);
        put(dst, widen5((v >> 10) & 31), widen5((v >> 5) & 31), widen5(v & 31), (v & 0x8000) ? 255 : 0);
    }
}

void r5g6b5_to_rgba8(const void* src, uint32_t pixel_count, uint8_t* dst) {
    const auto* s = static_cast<const uint8_t*>(src);
    for (uint32_t i = 0; i < pixel_count; ++i, s += 2, dst += 4) {
        const uint32_t v = pixel16(s);
        put(dst, widen5((v >> 11) & 31), widen6((v >> 5) & 63), widen5(v & 31), 255);
    }
}

void a4r4g4b4_to_rgba8(const void* src, uint32_t pixel_count, uint8_t* dst) {
    const auto* s = static_cast<const uint8_t*>(src);
    for (uint32_t i = 0; i < pixel_count; ++i, s += 2, dst += 4) {
        const uint32_t v = pixel16(s);
        put(dst, widen4((v >> 8) & 15), widen4((v >> 4) & 15), widen4(v & 15), widen4(v >> 12));
    }
}

}  // namespace xgraphics
