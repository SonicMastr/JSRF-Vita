// Vectorised forms of loops of the game's own C++ that cost much time on the Cortex-A9. They are not stand-ins for
// x86 assembly, unlike the other files of this folder; jet2/port/build/patch_source.py points the game's functions here.
#include "engine.h"

#if !defined(__i386__) && !defined(__x86_64__)

namespace {

// Three floats into lanes 0 to 2 (lane 3 zero), without reading past the third: a point array ends there.
inline float32x4_t load_point(const float * p) {
    return vcombine_f32(vld1_f32(p), vld1_lane_f32(p + 2, vdup_n_f32(0.0f), 0));
}

inline void store_point(float * p, float32x4_t point) {
    vst1_f32(p, vget_low_f32(point));
    vst1q_lane_f32(p + 2, point, 2);
}

}  // namespace

// CMGameGL::GetTransposedCurrentMatrix (0x00154360): out[row][column] = in[column][row]. The original copies the
// sixteen floats one by one through `this` and then swaps six pairs (transpose, 0x00154250); four vector loads and
// three kinds of shuffle leave the same words. Bytes are loaded and stored, so no alignment is assumed, and every row
// is read before the first is written.
void jet2_transposed_copy(float * out, const float * in) {
    const float32x4_t row0 = vreinterpretq_f32_u8(vld1q_u8((const uint8_t *)in));
    const float32x4_t row1 = vreinterpretq_f32_u8(vld1q_u8((const uint8_t *)(in + 4)));
    const float32x4_t row2 = vreinterpretq_f32_u8(vld1q_u8((const uint8_t *)(in + 8)));
    const float32x4_t row3 = vreinterpretq_f32_u8(vld1q_u8((const uint8_t *)(in + 12)));
    const float32x4x2_t upper = vtrnq_f32(row0, row1);   // {r0c0 r1c0 r0c2 r1c2}, {r0c1 r1c1 r0c3 r1c3}
    const float32x4x2_t lower = vtrnq_f32(row2, row3);
    const float32x4_t column0 = vcombine_f32(vget_low_f32(upper.val[0]), vget_low_f32(lower.val[0]));
    const float32x4_t column1 = vcombine_f32(vget_low_f32(upper.val[1]), vget_low_f32(lower.val[1]));
    const float32x4_t column2 = vcombine_f32(vget_high_f32(upper.val[0]), vget_high_f32(lower.val[0]));
    const float32x4_t column3 = vcombine_f32(vget_high_f32(upper.val[1]), vget_high_f32(lower.val[1]));
    vst1q_u8((uint8_t *)out, vreinterpretq_u8_f32(column0));
    vst1q_u8((uint8_t *)(out + 4), vreinterpretq_u8_f32(column1));
    vst1q_u8((uint8_t *)(out + 8), vreinterpretq_u8_f32(column2));
    vst1q_u8((uint8_t *)(out + 12), vreinterpretq_u8_f32(column3));
}

// CSysColiManager::PointsBounds (0x00017CC0): the minimum and maximum of `count` (at least 1) points of three
// floats. Each lane selects as the game's fmin and fmax do (engine/MMath.cpp): fmin keeps the running value when
// point >= running, else takes the point; fmax takes the point when point >= running, else keeps the running value.
// So an unordered pair (a NaN) goes the same way. The scalar form cost two calls and a VMRS per comparison. (NEON
// compares a denormal as zero; positions in the world are never that small.)
void jet2_points_bounds(float * out_min, float * out_max, const float * points, uint32_t count) {
    float32x4_t lowest = load_point(points);
    float32x4_t highest = lowest;
    for (uint32_t i = 1; i < count; i++) {
        __builtin_prefetch(points + 3 * i + 24);   // three lines ahead: the capture's ELF waits here
        const float32x4_t point = load_point(points + 3 * i);
        lowest = vbslq_f32(vcgeq_f32(point, lowest), lowest, point);
        highest = vbslq_f32(vcgeq_f32(point, highest), point, highest);
    }
    store_point(out_min, lowest);
    store_point(out_max, highest);
}

#endif
