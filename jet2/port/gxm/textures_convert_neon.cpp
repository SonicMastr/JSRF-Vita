// The NEON kernels of textures_convert.h, for the Cortex-A9. textures_convert_neon.cpp is built only for ARM with NEON
// (and, on the PC, against tests/mem/neon_shim).
#include "prefetch.h"
#include "textures_convert.h"

#if defined(__ARM_NEON) || defined(JET2GXM_NEON_SHIM)

#include <arm_neon.h>

namespace jet2gxm::neon {

namespace {

inline uint32x4_t load_pixels(const uint8_t* p) { return vreinterpretq_u32_u8(vld1q_u8(p)); }
inline void store_pixels(uint8_t* p, uint32x4_t pixels) { vst1q_u8(p, vreinterpretq_u8_u32(pixels)); }

}  // namespace

void swizzle_bgra8_tiles(const uint8_t* src, uint32_t pitch, uint32_t width, uint32_t height, uint8_t* dst) {
    // Zipping rows y and y+1 gives (x0,y0) (x0,y1) (x1,y0) (x1,y1) in the low half and x2, x3 in the high half: the
    // Morton order of a 4x4 tile is low(rows 0,1), low(rows 2,3), high(rows 0,1), high(rows 2,3).
    const uint32_t grid_width = width / 4, grid_height = height / 4;
    const uint32_t mask_x = morton_index(grid_width - 1, 0, grid_width, grid_height);
    const uint32_t mask_y = morton_index(0, grid_height - 1, grid_width, grid_height);
    uint32_t row = 0;
    for (uint32_t y = 0; y < height; y += 4, row = (row - mask_y) & mask_y) {
        const uint8_t* line = src + size_t(y) * pitch;
        uint32_t column = 0;
        for (uint32_t x = 0; x < width; x += 4, column = (column - mask_x) & mask_x) {
            const uint8_t* at = line + size_t(x) * 4;
            for (uint32_t i = 0; i < 4; ++i) prefetch_ahead(at + size_t(pitch) * i);
            const uint32x4x2_t top = vzipq_u32(load_pixels(at), load_pixels(at + pitch));
            const uint32x4x2_t bottom = vzipq_u32(load_pixels(at + size_t(pitch) * 2), load_pixels(at + size_t(pitch) * 3));
            uint8_t* tile = dst + size_t(row | column) * 64;
            store_pixels(tile, top.val[0]);
            store_pixels(tile + 16, bottom.val[0]);
            store_pixels(tile + 32, top.val[1]);
            store_pixels(tile + 48, bottom.val[1]);
        }
    }
}

void halve_rows(const uint8_t* row0, const uint8_t* row1, uint32_t dst_width, uint8_t* out) {
    // Four output pixels from eight source pixels of each row: split even and odd pixels, add the four per channel in
    // 16 bits, then round and narrow (the same (sum + 2) >> 2 as the portable loop).
    uint32_t x = 0;
    for (; x + 4 <= dst_width; x += 4) {
        prefetch_ahead(row0 + x * 8);
        prefetch_ahead(row1 + x * 8);
        const uint32x4x2_t a = vuzpq_u32(load_pixels(row0 + x * 8), load_pixels(row0 + x * 8 + 16));
        const uint32x4x2_t b = vuzpq_u32(load_pixels(row1 + x * 8), load_pixels(row1 + x * 8 + 16));
        const uint8x16_t even0 = vreinterpretq_u8_u32(a.val[0]), odd0 = vreinterpretq_u8_u32(a.val[1]);
        const uint8x16_t even1 = vreinterpretq_u8_u32(b.val[0]), odd1 = vreinterpretq_u8_u32(b.val[1]);
        uint16x8_t low = vaddl_u8(vget_low_u8(even0), vget_low_u8(odd0));
        low = vaddq_u16(low, vaddl_u8(vget_low_u8(even1), vget_low_u8(odd1)));
        uint16x8_t high = vaddl_u8(vget_high_u8(even0), vget_high_u8(odd0));
        high = vaddq_u16(high, vaddl_u8(vget_high_u8(even1), vget_high_u8(odd1)));
        vst1q_u8(out + x * 4, vcombine_u8(vrshrn_n_u16(low, 2), vrshrn_n_u16(high, 2)));
    }
    if (x < dst_width) portable::halve_rows(row0 + x * 8, row1 + x * 8, dst_width - x, out + x * 4);
}

}  // namespace jet2gxm::neon

#endif
