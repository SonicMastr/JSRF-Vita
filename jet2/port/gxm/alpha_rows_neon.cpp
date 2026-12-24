// The NEON form of alpha_rows.h's loops, for the Cortex-A9. Built only for ARM with NEON (and, on the PC, against
// tests/mem/neon_shim). Each has a plain tail for the last texels of a row that is not a multiple of 16 long.
#include "alpha_rows.h"

#if defined(__ARM_NEON) || defined(JET2GXM_NEON_SHIM)

#include <arm_neon.h>

namespace jet2::gxm::neon {

namespace {

inline uint8_t smallest_lane(uint8x16_t values) {
    uint8x8_t least = vmin_u8(vget_low_u8(values), vget_high_u8(values));
    least = vpmin_u8(least, least);
    least = vpmin_u8(least, least);
    least = vpmin_u8(least, least);
    return vget_lane_u8(least, 0);
}

}  // namespace

void lower_column(const uint8_t* values, uint32_t count, uint8_t* column) {
    uint32_t i = 0;
    for (; i + 16 <= count; i += 16) vst1q_u8(column + i, vminq_u8(vld1q_u8(column + i), vld1q_u8(values + i)));
    portable::lower_column(values + i, count - i, column + i);
}

void lower_column_bgra8(const uint8_t* row, uint32_t width, uint8_t* column) {
    uint32_t i = 0;
    // VLD4 takes the four channels apart: the fourth is alpha
    for (; i + 16 <= width; i += 16) vst1q_u8(column + i, vminq_u8(vld1q_u8(column + i), vld4q_u8(row + 4 * i).val[3]));
    portable::lower_column_bgra8(row + 4 * i, width - i, column + i);
}

uint8_t smallest_alpha_bgra8(const uint8_t* row, uint32_t width) {
    uint32_t i = 0;
    uint8x16_t smallest = vdupq_n_u8(255);
    for (; i + 16 <= width; i += 16) smallest = vminq_u8(smallest, vld4q_u8(row + 4 * i).val[3]);
    const uint8_t least = smallest_lane(smallest), tail = portable::smallest_alpha_bgra8(row + 4 * i, width - i);
    return least < tail ? least : tail;
}

uint32_t zero_alphas_bgra8(const uint8_t* row, uint32_t width) {
    uint32_t i = 0, zero = 0;
    while (i + 16 <= width) {
        // a lane counts the zeros among its texels: subtracting the compare's 0xFF adds 1. 255 rounds before it wraps.
        uint8x16_t counts = vdupq_n_u8(0);
        for (uint32_t rounds = 0; rounds < 255 && i + 16 <= width; ++rounds, i += 16)
            counts = vsubq_u8(counts, vceqq_u8(vld4q_u8(row + 4 * i).val[3], vdupq_n_u8(0)));
        const uint32x4_t wide = vpaddlq_u16(vpaddlq_u8(counts));
        zero += vgetq_lane_u32(wide, 0) + vgetq_lane_u32(wide, 1) + vgetq_lane_u32(wide, 2) + vgetq_lane_u32(wide, 3);
    }
    return zero + portable::zero_alphas_bgra8(row + 4 * i, width - i);
}

}  // namespace jet2::gxm::neon

#endif
