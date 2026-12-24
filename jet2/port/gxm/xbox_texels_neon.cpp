// The NEON form of xbox_texels.h's tile loop, for the Cortex-A9. Built only for ARM with NEON (and, on the PC, against
// tests/mem/neon_shim).
//
// A tile's 16 texels are x0, y0, x1, y1 of their place (xbox_texels.h): the pairs 0, 2, 4, 6 of the first eight are the
// left and right halves of rows 0 and 1, so unzipping the pairs gives the two rows. 8 to 15 are rows 2 and 3.
#include "prefetch.h"
#include "xbox_texels.h"

#if defined(__ARM_NEON) || defined(JET2GXM_NEON_SHIM)

#include <arm_neon.h>

#include <cstddef>

namespace jet2gxm::neon {

namespace {

struct Pixels {
    uint8x8_t b, g, r, a;
};

inline uint8x8_t e5(uint8x8_t v) { return vorr_u8(vshl_n_u8(v, 3), vshr_n_u8(v, 2)); }
inline uint8x8_t e6(uint8x8_t v) { return vorr_u8(vshl_n_u8(v, 2), vshr_n_u8(v, 4)); }
inline uint8x8_t e4(uint8x8_t v) { return vorr_u8(vshl_n_u8(v, 4), v); }
inline uint8x8_t five(uint16x8_t v) { return vand_u8(vmovn_u16(v), vdup_n_u8(31)); }
inline uint8x8_t high(uint16x8_t v) { return vshrn_n_u16(v, 8); }

inline Pixels a1r5g5b5(uint16x8_t w) {
    return {e5(five(w)), e5(vand_u8(vshrn_n_u16(w, 5), vdup_n_u8(31))),
            e5(vand_u8(vshr_n_u8(high(w), 2), vdup_n_u8(31))), vtst_u8(high(w), vdup_n_u8(0x80))};
}
inline Pixels x1r5g5b5(uint16x8_t w) {
    Pixels p = a1r5g5b5(w);
    p.a = vdup_n_u8(255);
    return p;
}
inline Pixels a4r4g4b4(uint16x8_t w) {
    const uint8x8_t low = vmovn_u16(w), top = high(w), nibble = vdup_n_u8(15);
    return {e4(vand_u8(low, nibble)), e4(vshr_n_u8(low, 4)), e4(vand_u8(top, nibble)), e4(vshr_n_u8(top, 4))};
}
inline Pixels r5g6b5(uint16x8_t w) {
    return {e5(five(w)), e6(vand_u8(vshrn_n_u16(w, 5), vdup_n_u8(63))), e5(vshr_n_u8(high(w), 3)), vdup_n_u8(255)};
}

// Two rows of four pixels from the eight texels of `both` (row 0 in the low half, row 1 in the high).
inline void store_rows(const Pixels& p, uint32_t* row0, uint32_t* row1) {
    const uint8x8x2_t bg = vzip_u8(p.b, p.g), ra = vzip_u8(p.r, p.a);
    const uint16x4x2_t first = vzip_u16(vreinterpret_u16_u8(bg.val[0]), vreinterpret_u16_u8(ra.val[0]));
    const uint16x4x2_t second = vzip_u16(vreinterpret_u16_u8(bg.val[1]), vreinterpret_u16_u8(ra.val[1]));
    vst1q_u16(reinterpret_cast<uint16_t*>(row0), vcombine_u16(first.val[0], first.val[1]));
    vst1q_u16(reinterpret_cast<uint16_t*>(row1), vcombine_u16(second.val[0], second.val[1]));
}

// The eight texels of two rows of a tile, the first row in the low half.
inline uint16x8_t two_rows(uint16x8_t eight) {
    const uint32x4_t pairs = vreinterpretq_u32_u16(eight);
    const uint32x2x2_t rows = vuzp_u32(vget_low_u32(pairs), vget_high_u32(pairs));
    return vcombine_u16(vreinterpret_u16_u32(rows.val[0]), vreinterpret_u16_u32(rows.val[1]));
}

template <Pixels (*Convert)(uint16x8_t)>
void tiles16(const uint16_t* src, uint32_t width, uint32_t height, uint32_t* out) {
    for_each_tile(width, height, [=](uint32_t tile, uint32_t x, uint32_t y) {
        const uint16_t* from = src + static_cast<size_t>(tile) * 16;
        uint32_t* at = out + static_cast<size_t>(y) * width + x;
        prefetch_ahead(from);   // a tile is one line
        store_rows(Convert(two_rows(vld1q_u16(from))), at, at + width);
        store_rows(Convert(two_rows(vld1q_u16(from + 8))), at + 2 * width, at + 3 * width);
    });
}

// `set` is or-ed into every pixel: the alpha of the format that has none.
void tiles32(const uint32_t* src, uint32_t width, uint32_t height, uint32_t* out, uint32_t set) {
    for_each_tile(width, height, [=](uint32_t tile, uint32_t x, uint32_t y) {
        const uint32_t* from = src + static_cast<size_t>(tile) * 16;
        uint32_t* at = out + static_cast<size_t>(y) * width + x;
        const uint32x4_t alpha = vdupq_n_u32(set);
        prefetch_ahead(from);   // a tile is two lines
        prefetch_ahead(from + 8);
        for (uint32_t half = 0; half < 2; ++half, at += 2 * width) {
            const uint32x4_t left = vld1q_u32(from + 8 * half), right = vld1q_u32(from + 8 * half + 4);
            vst1q_u32(at, vorrq_u32(vcombine_u32(vget_low_u32(left), vget_low_u32(right)), alpha));
            vst1q_u32(at + width, vorrq_u32(vcombine_u32(vget_high_u32(left), vget_high_u32(right)), alpha));
        }
    });
}

}  // namespace

void convert_xbox_tiles(uint32_t format, const void* src, uint32_t width, uint32_t height, uint32_t* out) {
    const uint16_t* words = static_cast<const uint16_t*>(src);
    switch (format) {
        case 0x02: tiles16<a1r5g5b5>(words, width, height, out); break;
        case 0x03: tiles16<x1r5g5b5>(words, width, height, out); break;
        case 0x04: tiles16<a4r4g4b4>(words, width, height, out); break;
        case 0x05: tiles16<r5g6b5>(words, width, height, out); break;
        case 0x06: tiles32(static_cast<const uint32_t*>(src), width, height, out, 0); break;
        case 0x07: tiles32(static_cast<const uint32_t*>(src), width, height, out, 0xFF000000); break;
        default: break;
    }
}

}  // namespace jet2gxm::neon

#endif
