// The NEON intrinsics jet2/port/engine/GameLoops.cpp, engine.h and calls/bone_transpose.h use, lane by lane in portable
// C++, so that the loops can be compared with scalar code on a PC. (NEON's flush of denormals to zero is not reproduced:
// positions are never that small.)
#pragma once

#include <math.h>
#include <stdint.h>
#include <string.h>

struct float32x2_t { float lane[2]; };
struct float32x4_t { float lane[4]; };
struct float32x4x2_t { float32x4_t val[2]; };
struct float32x4x4_t { float32x4_t val[4]; };
struct uint8x16_t { uint8_t lane[16]; };
struct uint32x4_t { uint32_t lane[4]; };

inline float32x2_t vld1_f32(const float * p) { return { { p[0], p[1] } }; }
inline void vst1q_f32(float * p, float32x4_t v) { memcpy(p, v.lane, 16); }
// VLD4: four registers from sixteen floats, val[j] taking every fourth one from the j-th on.
inline float32x4x4_t vld4q_f32(const float * p) {
    float32x4x4_t v;
    for (int i = 0; i < 16; i++) memcpy(&v.val[i % 4].lane[i / 4], p + i, 4);
    return v;
}
inline float32x2_t vdup_n_f32(float x) { return { { x, x } }; }
inline float32x2_t vld1_lane_f32(const float * p, float32x2_t v, int i) { v.lane[i] = *p; return v; }
inline float32x4_t vcombine_f32(float32x2_t a, float32x2_t b) { return { { a.lane[0], a.lane[1], b.lane[0], b.lane[1] } }; }
inline float32x2_t vget_low_f32(float32x4_t v) { return { { v.lane[0], v.lane[1] } }; }
inline float32x2_t vget_high_f32(float32x4_t v) { return { { v.lane[2], v.lane[3] } }; }
inline void vst1_f32(float * p, float32x2_t v) { memcpy(p, v.lane, 8); }
inline void vst1q_lane_f32(float * p, float32x4_t v, int i) { *p = v.lane[i]; }
inline uint8x16_t vld1q_u8(const uint8_t * p) { uint8x16_t v; memcpy(v.lane, p, 16); return v; }
inline void vst1q_u8(uint8_t * p, uint8x16_t v) { memcpy(p, v.lane, 16); }
inline float32x4_t vreinterpretq_f32_u8(uint8x16_t v) { float32x4_t r; memcpy(r.lane, v.lane, 16); return r; }
inline uint8x16_t vreinterpretq_u8_f32(float32x4_t v) { uint8x16_t r; memcpy(r.lane, v.lane, 16); return r; }

inline float32x4_t vld1q_f32(const float * p) { return { { p[0], p[1], p[2], p[3] } }; }
inline float32x4_t vld1q_dup_f32(const float * p) { return { { p[0], p[0], p[0], p[0] } }; }
inline float32x4_t vmulq_f32(float32x4_t a, float32x4_t b) {
    float32x4_t r;
    for (int i = 0; i < 4; i++) r.lane[i] = a.lane[i] * b.lane[i];
    return r;
}
inline float32x4_t vaddq_f32(float32x4_t a, float32x4_t b) {
    float32x4_t r;
    for (int i = 0; i < 4; i++) r.lane[i] = a.lane[i] + b.lane[i];
    return r;
}

inline float32x4x2_t vtrnq_f32(float32x4_t a, float32x4_t b) {
    return { { { { a.lane[0], b.lane[0], a.lane[2], b.lane[2] } }, { { a.lane[1], b.lane[1], a.lane[3], b.lane[3] } } } };
}

inline uint32x4_t vcgeq_f32(float32x4_t a, float32x4_t b) {
    uint32x4_t r;
    for (int i = 0; i < 4; i++) r.lane[i] = a.lane[i] >= b.lane[i] ? 0xFFFFFFFFu : 0;
    return r;
}

inline float32x4_t vbslq_f32(uint32x4_t mask, float32x4_t a, float32x4_t b) {
    float32x4_t r;
    for (int i = 0; i < 4; i++) {
        uint32_t x, y;
        memcpy(&x, &a.lane[i], 4);
        memcpy(&y, &b.lane[i], 4);
        const uint32_t bits = (x & mask.lane[i]) | (y & ~mask.lane[i]);
        memcpy(&r.lane[i], &bits, 4);
    }
    return r;
}

// engine.h's estimates (RCPSS, RSQRTSS): declared so that its unused inline functions compile.
float32x2_t vrecpe_f32(float32x2_t);
float32x2_t vmul_f32(float32x2_t, float32x2_t);
float32x2_t vrecps_f32(float32x2_t, float32x2_t);
float32x2_t vrsqrte_f32(float32x2_t);
float32x2_t vrsqrts_f32(float32x2_t, float32x2_t);
float vget_lane_f32(float32x2_t, int);
