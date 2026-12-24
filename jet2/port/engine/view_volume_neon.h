// engine::sphere_visibility (view_volume.h) on a sphere that is in a NEON register, with one value read back by the
// core. The scalar form loads the sphere word by word and waits for the float flags after each of up to eight compares;
// where the sphere has just been computed by NEON a Cortex-A9 also waits for the registers' store to reach memory.
// The same operations on the same values, lane by lane, so the same answer for every input, NaN and infinity
// included. One difference: NEON takes a denormal as zero. A sphere made by the matrix stack holds none (NEON made
// it), the view volume's constants are ordinary numbers, and a mesh's radius is zero or far above the denormals.
#pragma once

#include <arm_neon.h>

namespace engine {

// `sphere` is x, y, z and the radius, in view space; `volume` and the answers are classify_sphere's (view_volume.h),
// and 0 too for a sphere behind the far plane or before the near one.
inline unsigned sphere_visibility_neon(float32x4_t sphere, const float (*volume)[2], const float * near_plane,
                                       const float * far_plane) {
    const float32x2_t low = vget_low_f32(sphere);    // x, y
    const float32x2_t high = vget_high_f32(sphere);  // z, radius
    const float32x4_t z = vdupq_lane_f32(high, 0);
    const float32x4_t w = vdupq_lane_f32(high, 1);

    // one lane a side, in this order: top (y), left (x), right (x), bottom (y)
    const float32x4_t coordinates = vcombine_f32(vrev64_f32(low), low);
    const float32x4x2_t sides = vld2q_f32(&volume[0][0]);   // the four secants, the four slopes
    const float32x4_t reach = vmulq_f32(w, sides.val[0]);
    const float32x4_t limit = vmulq_f32(z, sides.val[1]);

    // edge = coordinate - radius * secant for the top and right sides, + for the left and bottom sides
    static const uint32_t kAdds[4] = {0, 0xFFFFFFFFu, 0, 0xFFFFFFFFu};
    const float32x4_t edges = vbslq_f32(vld1q_u32(kAdds), vaddq_f32(coordinates, reach),
                                        vsubq_f32(coordinates, reach));

    // a side rejects with "edge >= limit" (top, right) or with "not edge > limit" (left, bottom)
    static const uint32_t kGreaterOrEqual[4] = {0xFFFFFFFFu, 0, 0xFFFFFFFFu, 0};
    const uint32x4_t rejects = vbslq_u32(vld1q_u32(kGreaterOrEqual), vcgeq_f32(edges, limit),
                                         vmvnq_u32(vcgtq_f32(edges, limit)));

    // the side that counts: top when y >= 0 and bottom when not, right when x > 0 and left when not
    const float32x4_t zero = vdupq_n_f32(0.0f);
    static const uint32_t kTopAndBottom[4] = {0xFFFFFFFFu, 0, 0, 0xFFFFFFFFu};
    static const uint32_t kNegated[4] = {0, 0xFFFFFFFFu, 0, 0xFFFFFFFFu};
    const uint32x4_t counts = veorq_u32(vbslq_u32(vld1q_u32(kTopAndBottom), vcgeq_f32(coordinates, zero),
                                                  vcgtq_f32(coordinates, zero)),
                                        vld1q_u32(kNegated));
    const uint32x4_t out_sides = vandq_u32(rejects, counts);

    const float32x4_t near4 = vld1q_dup_f32(near_plane);
    const uint32x4_t beyond_near = vcgtq_f32(vaddq_f32(z, w), near4);   // z + radius > near
    const float32x4_t near_side = vsubq_f32(z, w);
    const uint32x4_t past_far = vcgeq_f32(near_side, vld1q_dup_f32(far_plane));
    const uint32x4_t between = vbicq_u32(beyond_near, past_far);

    // 1, or 2 when z - radius is not >= the near plane
    const uint32x4_t code = vbslq_u32(vcgeq_f32(near_side, near4), vdupq_n_u32(1), vdupq_n_u32(2));

    uint32x2_t outside = vorr_u32(vget_low_u32(out_sides), vget_high_u32(out_sides));
    outside = vpmax_u32(outside, outside);
    uint32x2_t visible = vbic_u32(vand_u32(vget_low_u32(code), vget_low_u32(between)), outside);
#ifdef __arm__
    // kept whole in NEON: the compiler would otherwise move two words to the core and finish there, waiting twice
    __asm__("" : "+w"(visible));
#endif
    return vget_lane_u32(visible, 0);
}

}  // namespace engine
