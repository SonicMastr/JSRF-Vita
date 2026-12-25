// engine::box_outside (view_box.h) in NEON: the same operations on the same values, four planes to a register, so the
// same answer for every input, NaN and infinity included, with one value read back by the core. One difference: NEON
// takes a denormal as zero, and a box, a matrix of the stack and the view volume's constants hold none.
#pragma once

#include <arm_neon.h>

#include "view_box.h"

namespace engine {

// (y, x, x, y) of a point's (x, y, z, w): the coordinate that each side, in the volume's order, is measured along.
inline float32x4_t across_sides(float32x4_t point) {
    const float32x2_t low = vget_low_f32(point);
    return vcombine_f32(vrev64_f32(low), low);
}

// The point's z in all four lanes.
inline float32x4_t depth_of(float32x4_t point) { return vdupq_lane_f32(vget_high_f32(point), 0); }

inline bool box_outside_neon(const Box & box, const float * matrix, const float (*volume)[2], const float * near_plane,
                             const float * far_plane) {
    const float32x4_t row0 = vld1q_f32(matrix);
    const float32x4_t row1 = vld1q_f32(matrix + 4);
    const float32x4_t row2 = vld1q_f32(matrix + 8);
    const float32x4_t row3 = vld1q_f32(matrix + 12);
    const float32x4_t local = vld1q_f32(box.centre);
    const float32x4_t half = vld1q_f32(box.half);

    // the box in view space
    float32x4_t centre = vaddq_f32(row3, vmulq_f32(row0, vdupq_lane_f32(vget_low_f32(local), 0)));
    centre = vaddq_f32(centre, vmulq_f32(row1, vdupq_lane_f32(vget_low_f32(local), 1)));
    centre = vaddq_f32(centre, vmulq_f32(row2, vdupq_lane_f32(vget_high_f32(local), 0)));
    const float32x4_t a = vmulq_f32(row0, vdupq_lane_f32(vget_low_f32(half), 0));
    const float32x4_t b = vmulq_f32(row1, vdupq_lane_f32(vget_low_f32(half), 1));
    const float32x4_t c = vmulq_f32(row2, vdupq_lane_f32(vget_high_f32(half), 0));

    // the four sides, in the volume's order: top, left, right, bottom
    const float32x4_t slopes = vld2q_f32(&volume[0][0]).val[1];
    const float32x4_t coordinate = across_sides(centre);
    const float32x4_t sloped = vmulq_f32(slopes, depth_of(centre));
    static const float kSign[4] = {1.0f, -1.0f, 1.0f, -1.0f};
    const float32x4_t value = vmulq_f32(vsubq_f32(coordinate, sloped), vld1q_f32(kSign));
    const float32x4_t reach =
        vaddq_f32(vaddq_f32(vabsq_f32(vsubq_f32(across_sides(a), vmulq_f32(slopes, depth_of(a)))),
                            vabsq_f32(vsubq_f32(across_sides(b), vmulq_f32(slopes, depth_of(b))))),
                  vabsq_f32(vsubq_f32(across_sides(c), vmulq_f32(slopes, depth_of(c)))));
    const float32x4_t margin = vmulq_f32(
        vaddq_f32(vaddq_f32(vabsq_f32(coordinate), vabsq_f32(sloped)), reach), vdupq_n_f32(kBoxMargin));
    const uint32x4_t beyond_side = vcgtq_f32(vsubq_f32(value, reach), margin);

    // near and far, in lanes 0 and 1 (2 and 3 are the same again)
    float32x2_t both = vld1_dup_f32(near_plane);
    both = vld1_lane_f32(far_plane, both, 1);
    const float32x4_t limits = vcombine_f32(both, both);
    static const float kBeyond[4] = {-1.0f, 1.0f, -1.0f, 1.0f};
    const float32x4_t depth_value = vmulq_f32(vsubq_f32(depth_of(centre), limits), vld1q_f32(kBeyond));
    const float32x4_t depth_reach =
        vaddq_f32(vaddq_f32(vabsq_f32(depth_of(a)), vabsq_f32(depth_of(b))), vabsq_f32(depth_of(c)));
    const float32x4_t depth_margin =
        vmulq_f32(vaddq_f32(vaddq_f32(vabsq_f32(limits), vabsq_f32(depth_of(centre))), depth_reach),
                  vdupq_n_f32(kBoxMargin));
    const uint32x4_t beyond_depth = vcgtq_f32(vsubq_f32(depth_value, depth_reach), depth_margin);
    const uint32x4_t beyond = vorrq_u32(beyond_side, beyond_depth);

    // every number is finite: x - x is zero, but NaN for an infinity and a NaN, and a NaN stays in a sum
    float32x4_t nothing = vaddq_f32(vaddq_f32(vsubq_f32(centre, centre), vsubq_f32(a, a)),
                                    vaddq_f32(vsubq_f32(b, b), vsubq_f32(c, c)));
    nothing = vaddq_f32(nothing, vaddq_f32(vsubq_f32(slopes, slopes), vsubq_f32(limits, limits)));
    const uint32x4_t finite = vceqq_f32(nothing, vdupq_n_f32(0.0f));

    // ... and the matrix is affine: its column 3 is 0, 0, 0, 1
    const float32x4_t ends01 = vtrnq_f32(row0, row1).val[1];   // (row0.y, row1.y, row0.w, row1.w)
    const float32x4_t ends23 = vtrnq_f32(row2, row3).val[1];
    static const float kColumn[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    const uint32x4_t affine =
        vceqq_f32(vcombine_f32(vget_high_f32(ends01), vget_high_f32(ends23)), vld1q_f32(kColumn));
    const uint32x4_t refused = vorrq_u32(vmvnq_u32(finite), vmvnq_u32(affine));

    // beyond any plane, and nothing in any lane refuses the box
    uint32x2_t any_beyond = vorr_u32(vget_low_u32(beyond), vget_high_u32(beyond));
    any_beyond = vpmax_u32(any_beyond, any_beyond);
    uint32x2_t any_refused = vorr_u32(vget_low_u32(refused), vget_high_u32(refused));
    any_refused = vpmax_u32(any_refused, any_refused);
    uint32x2_t answer = vbic_u32(any_beyond, any_refused);
#ifdef __arm__
    // kept whole in NEON (view_volume_neon.h): the compiler would otherwise move two words to the core and finish there
    __asm__("" : "+w"(answer));
#endif
    return vget_lane_u32(answer, 0) != 0;
}

}  // namespace engine
