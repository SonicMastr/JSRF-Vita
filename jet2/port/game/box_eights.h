// jet2/port/game: boxes kept in eights, to be tested against a place eight at a time. triangle_boxes.h keeps those of a
// stage's collision triangles, region_boxes.h those of its regions.
//
// A side is kept as a whole number of steps from the table's origin, in 16 bits: 12 bytes a box. The steps are rounded
// outwards, and every place, a side's as well as a question's, goes through the same subtraction, product and
// conversion, none of which turns an order round. So a place within a box is within the kept one.
#pragma once

#include <arm_neon.h>
#include <stddef.h>
#include <stdint.h>

namespace jet2_boxes {

constexpr float kSteps = 65000.0f;   // over the longest way along an axis

struct Eight {
    uint16_t low[3][8], high[3][8];   // x, y, z
};
struct Table {
    float origin[4], steps[4];   // a side is (place - origin) * steps
    Eight eights[1];
};

// A place in whole steps: VCVT takes the fraction away and holds the number within 0 and 2^32 - 1.
inline uint32x4_t whole(float32x4_t place, const float * origin, const float * steps) {
    const float32x4_t at = vmulq_f32(vsubq_f32(place, vld1q_f32(origin)), vld1q_f32(steps));
#ifdef __arm__
    // by hand: the intrinsic becomes a C++ conversion, undefined out of range, which build/x86_float_casts.py refuses
    uint32x4_t out;
    __asm__("vcvt.u32.f32 %q0, %q1" : "=w"(out) : "w"(at));
    return out;
#else
    return vcvtq_u32_f32(at);
#endif
}

// One step further out than it needs to be, and within 16 bits.
inline uint16x4_t low_steps(float32x4_t place, const float * origin, const float * steps) {
    return vqmovn_u32(vqsubq_u32(whole(place, origin, steps), vdupq_n_u32(1)));
}
inline uint16x4_t high_steps(float32x4_t place, const float * origin, const float * steps) {
    return vqmovn_u32(vqaddq_u32(whole(place, origin, steps), vdupq_n_u32(2)));
}

inline void put(Eight & eight, uint32_t place, const uint16_t * low, const uint16_t * high) {
    for (int axis = 0; axis < 3; axis++) {
        eight.low[axis][place] = low[axis];
        eight.high[axis][place] = high[axis];
    }
}

// Which of eight boxes reach into low to high along one axis.
inline uint16x8_t touch(const Eight & eight, int axis, uint16x8_t low, uint16x8_t high) {
    return vandq_u16(vcleq_u16(vld1q_u16(eight.low[axis]), high), vcgeq_u16(vld1q_u16(eight.high[axis]), low));
}

}  // namespace jet2_boxes
