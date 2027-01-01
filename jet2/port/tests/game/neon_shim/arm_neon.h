// The NEON intrinsics that jet2/port's engine/GameLoops.cpp, engine/engine.h, calls/bone_transpose.h, game/people.h
// and game/collision_far.h use, lane by lane in portable C++, so that the loops can be compared with scalar code on a
// PC. (NEON's flush of denormals to zero is reproduced only for collision_far.h's compares and minima: elsewhere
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
struct uint16x4_t { uint16_t lane[4]; };
struct uint16x8_t { uint16_t lane[8]; };
struct uint8x8_t { uint8_t lane[8]; };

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

// people.h's
inline float32x4x2_t vld2q_lane_f32(const float * p, float32x4x2_t v, int i) {
    v.val[0].lane[i] = p[0];
    v.val[1].lane[i] = p[1];
    return v;
}
inline float32x4_t vabsq_f32(float32x4_t v) {
    for (float & lane : v.lane) lane = fabsf(lane);
    return v;
}
inline uint32x4_t vcltq_f32(float32x4_t a, float32x4_t b) {
    uint32x4_t r;
    for (int i = 0; i < 4; i++) r.lane[i] = a.lane[i] < b.lane[i] ? 0xFFFFFFFFu : 0;
    return r;
}
inline uint32x4_t vdupq_n_u32(uint32_t x) { return { { x, x, x, x } }; }
inline uint32x4_t vld1q_u32(const uint32_t * p) { return { { p[0], p[1], p[2], p[3] } }; }
inline void vst1q_u32(uint32_t * p, uint32x4_t v) { memcpy(p, v.lane, 16); }
inline uint32x4_t vtstq_u32(uint32x4_t a, uint32x4_t b) {
    for (int i = 0; i < 4; i++) a.lane[i] = (a.lane[i] & b.lane[i]) != 0 ? 0xFFFFFFFFu : 0;
    return a;
}
inline uint32x4_t vorrq_u32(uint32x4_t a, uint32x4_t b) {
    for (int i = 0; i < 4; i++) a.lane[i] |= b.lane[i];
    return a;
}
inline uint32x4_t vbicq_u32(uint32x4_t a, uint32x4_t b) {
    for (int i = 0; i < 4; i++) a.lane[i] &= ~b.lane[i];
    return a;
}
inline uint32x4_t vbslq_u32(uint32x4_t mask, uint32x4_t a, uint32x4_t b) {
    for (int i = 0; i < 4; i++) a.lane[i] = (a.lane[i] & mask.lane[i]) | (b.lane[i] & ~mask.lane[i]);
    return a;
}
inline uint16x4_t vmovn_u32(uint32x4_t v) {
    return { { uint16_t(v.lane[0]), uint16_t(v.lane[1]), uint16_t(v.lane[2]), uint16_t(v.lane[3]) } };
}
inline uint16x8_t vcombine_u16(uint16x4_t a, uint16x4_t b) {
    uint16x8_t r;
    memcpy(r.lane, a.lane, 8);
    memcpy(r.lane + 4, b.lane, 8);
    return r;
}
inline uint8x8_t vmovn_u16(uint16x8_t v) {
    uint8x8_t r;
    for (int i = 0; i < 8; i++) r.lane[i] = uint8_t(v.lane[i]);
    return r;
}
inline uint8x8_t vdup_n_u8(uint8_t x) { return { { x, x, x, x, x, x, x, x } }; }
inline uint8x8_t vand_u8(uint8x8_t a, uint8x8_t b) {
    for (int i = 0; i < 8; i++) a.lane[i] &= b.lane[i];
    return a;
}
inline uint8x8_t vorr_u8(uint8x8_t a, uint8x8_t b) {
    for (int i = 0; i < 8; i++) a.lane[i] |= b.lane[i];
    return a;
}
inline void vst1_u8(uint8_t * p, uint8x8_t v) { memcpy(p, v.lane, 8); }

// collision_far.h's. NEON compares and takes minima with denormals flushed to zero (their sign kept), and VMIN and
// VMAX give a NaN when either side is one; VCGT is false for a NaN.
struct uint32x2_t { uint32_t lane[2]; };
inline float flushed(float x) { return x != 0 && fabsf(x) < 1.17549435e-38f ? copysignf(0.0f, x) : x; }
inline float32x4_t vminq_f32(float32x4_t a, float32x4_t b) {
    float32x4_t r;
    for (int i = 0; i < 4; i++) {
        const float x = flushed(a.lane[i]), y = flushed(b.lane[i]);
        r.lane[i] = isnan(x) || isnan(y) ? NAN : (y < x || (y == x && signbit(y)) ? y : x);
    }
    return r;
}
inline float32x4_t vmaxq_f32(float32x4_t a, float32x4_t b) {
    float32x4_t r;
    for (int i = 0; i < 4; i++) {
        const float x = flushed(a.lane[i]), y = flushed(b.lane[i]);
        r.lane[i] = isnan(x) || isnan(y) ? NAN : (y > x || (y == x && !signbit(y)) ? y : x);
    }
    return r;
}
inline uint32x4_t vcgtq_f32(float32x4_t a, float32x4_t b) {
    uint32x4_t r;
    for (int i = 0; i < 4; i++) r.lane[i] = flushed(a.lane[i]) > flushed(b.lane[i]) ? 0xFFFFFFFFu : 0;
    return r;
}
inline float32x2_t vld1_dup_f32(const float * p) { return { { p[0], p[0] } }; }
inline float32x4_t vsetq_lane_f32(float x, float32x4_t v, int i) { v.lane[i] = x; return v; }
inline uint32x2_t vget_low_u32(uint32x4_t v) { return { { v.lane[0], v.lane[1] } }; }
inline uint32x2_t vget_high_u32(uint32x4_t v) { return { { v.lane[2], v.lane[3] } }; }
inline uint32x2_t vorr_u32(uint32x2_t a, uint32x2_t b) { return { { a.lane[0] | b.lane[0], a.lane[1] | b.lane[1] } }; }
inline uint32x2_t vpmax_u32(uint32x2_t a, uint32x2_t b) {
    return { { a.lane[0] > a.lane[1] ? a.lane[0] : a.lane[1], b.lane[0] > b.lane[1] ? b.lane[0] : b.lane[1] } };
}
inline uint32_t vget_lane_u32(uint32x2_t v, int i) { return v.lane[i]; }

// matrix_ops.h's, view_volume_neon.h's and view_box_neon.h's.
inline float32x4_t vdupq_n_f32(float x) { return { { x, x, x, x } }; }
inline float32x4_t vdupq_lane_f32(float32x2_t v, int i) { return vdupq_n_f32(v.lane[i]); }
inline float32x4_t vsubq_f32(float32x4_t a, float32x4_t b) {
    float32x4_t r;
    for (int i = 0; i < 4; i++) r.lane[i] = a.lane[i] - b.lane[i];
    return r;
}
inline float vgetq_lane_f32(float32x4_t v, int i) { return v.lane[i]; }
inline float32x2_t vrev64_f32(float32x2_t v) { return { { v.lane[1], v.lane[0] } }; }
inline float32x4_t vmulq_lane_f32(float32x4_t a, float32x2_t v, int i) { return vmulq_f32(a, vdupq_n_f32(v.lane[i])); }
inline float32x2_t vneg_f32(float32x2_t v) { return { { -v.lane[0], -v.lane[1] } }; }
struct float32x2x2_t { float32x2_t val[2]; };
inline float32x2x2_t vzip_f32(float32x2_t a, float32x2_t b) {
    return { { { { a.lane[0], b.lane[0] } }, { { a.lane[1], b.lane[1] } } } };
}
inline float32x4x2_t vld2q_f32(const float * p) {
    float32x4x2_t v;
    for (int i = 0; i < 8; i++) memcpy(&v.val[i % 2].lane[i / 2], p + i, 4);
    return v;
}
inline uint32x4_t vceqq_f32(float32x4_t a, float32x4_t b) {
    uint32x4_t r;
    for (int i = 0; i < 4; i++) r.lane[i] = a.lane[i] == b.lane[i] ? 0xFFFFFFFFu : 0;
    return r;
}
inline uint32x4_t vmvnq_u32(uint32x4_t a) {
    for (uint32_t & lane : a.lane) lane = ~lane;
    return a;
}
inline uint32x4_t veorq_u32(uint32x4_t a, uint32x4_t b) {
    for (int i = 0; i < 4; i++) a.lane[i] ^= b.lane[i];
    return a;
}
inline uint32x4_t vandq_u32(uint32x4_t a, uint32x4_t b) {
    for (int i = 0; i < 4; i++) a.lane[i] &= b.lane[i];
    return a;
}
inline uint32x2_t vand_u32(uint32x2_t a, uint32x2_t b) { return { { a.lane[0] & b.lane[0], a.lane[1] & b.lane[1] } }; }
inline uint32x2_t vbic_u32(uint32x2_t a, uint32x2_t b) { return { { a.lane[0] & ~b.lane[0], a.lane[1] & ~b.lane[1] } }; }

// colour_pack.h's
struct int32x4_t { int32_t lane[4]; };
struct uint32x2x2_t { uint32x2_t val[2]; };
inline int32x4_t vld1q_s32(const int32_t * p) { return { { p[0], p[1], p[2], p[3] } }; }
inline int32x4_t vdupq_n_s32(int32_t x) { return { { x, x, x, x } }; }
inline int32x4_t vreinterpretq_s32_f32(float32x4_t v) { int32x4_t r; memcpy(r.lane, v.lane, 16); return r; }
inline uint32x4_t vreinterpretq_u32_s32(int32x4_t v) { uint32x4_t r; memcpy(r.lane, v.lane, 16); return r; }
inline int32x4_t vsubq_s32(int32x4_t a, int32x4_t b) {
    for (int i = 0; i < 4; i++) a.lane[i] = int32_t(uint32_t(a.lane[i]) - uint32_t(b.lane[i]));
    return a;
}
// VSHL by a register, for shifts of 0 and up: 32 and more leave nothing.
inline int32x4_t vshlq_s32(int32x4_t a, int32x4_t by) {
    for (int i = 0; i < 4; i++) a.lane[i] = by.lane[i] > 31 ? 0 : int32_t(uint32_t(a.lane[i]) << by.lane[i]);
    return a;
}
inline uint32x4_t vcaleq_f32(float32x4_t a, float32x4_t b) {
    uint32x4_t r;
    for (int i = 0; i < 4; i++) r.lane[i] = fabsf(a.lane[i]) <= fabsf(b.lane[i]) ? 0xFFFFFFFFu : 0;
    return r;
}
inline uint32x2_t vrev64_u32(uint32x2_t v) { return { { v.lane[1], v.lane[0] } }; }
inline uint32x2x2_t vzip_u32(uint32x2_t a, uint32x2_t b) {
    return { { { { a.lane[0], b.lane[0] } }, { { a.lane[1], b.lane[1] } } } };
}

// triangle_boxes.h's. VCVT to unsigned truncates and holds the result within 0 and 2^32 - 1; a NaN gives 0.
inline uint32x4_t vcvtq_u32_f32(float32x4_t v) {
    uint32x4_t r;
    for (int i = 0; i < 4; i++) {
        const float x = v.lane[i];
        r.lane[i] = !(x > 0.0f) ? 0 : x >= 4294967296.0f ? 0xFFFFFFFFu : uint32_t(x);
    }
    return r;
}
inline uint32x4_t vqsubq_u32(uint32x4_t a, uint32x4_t b) {
    for (int i = 0; i < 4; i++) a.lane[i] = a.lane[i] > b.lane[i] ? a.lane[i] - b.lane[i] : 0;
    return a;
}
inline uint32x4_t vqaddq_u32(uint32x4_t a, uint32x4_t b) {
    for (int i = 0; i < 4; i++) a.lane[i] = a.lane[i] > 0xFFFFFFFFu - b.lane[i] ? 0xFFFFFFFFu : a.lane[i] + b.lane[i];
    return a;
}
inline uint16x4_t vqmovn_u32(uint32x4_t v) {
    uint16x4_t r;
    for (int i = 0; i < 4; i++) r.lane[i] = v.lane[i] > 65535 ? 65535 : uint16_t(v.lane[i]);
    return r;
}
inline void vst1_u16(uint16_t * p, uint16x4_t v) { memcpy(p, v.lane, 8); }
inline uint16x8_t vld1q_u16(const uint16_t * p) { uint16x8_t r; memcpy(r.lane, p, 16); return r; }
inline uint16x8_t vdupq_lane_u16(uint16x4_t v, int i) {
    uint16x8_t r;
    for (int k = 0; k < 8; k++) r.lane[k] = v.lane[i];
    return r;
}
inline uint16x8_t vcleq_u16(uint16x8_t a, uint16x8_t b) {
    for (int i = 0; i < 8; i++) a.lane[i] = a.lane[i] <= b.lane[i] ? 0xFFFF : 0;
    return a;
}
inline uint16x8_t vcgeq_u16(uint16x8_t a, uint16x8_t b) { return vcleq_u16(b, a); }
inline uint16x8_t vandq_u16(uint16x8_t a, uint16x8_t b) {
    for (int i = 0; i < 8; i++) a.lane[i] &= b.lane[i];
    return a;
}

// region_boxes.h's.
inline uint8x8_t vld1_u8(const uint8_t * p) { uint8x8_t r; memcpy(r.lane, p, 8); return r; }
inline uint8_t vget_lane_u8(uint8x8_t v, int i) { return v.lane[i]; }
inline uint8x8_t vpadd_u8(uint8x8_t a, uint8x8_t b) {
    uint8x8_t r;
    for (int i = 0; i < 4; i++) {
        r.lane[i] = uint8_t(a.lane[2 * i] + a.lane[2 * i + 1]);
        r.lane[4 + i] = uint8_t(b.lane[2 * i] + b.lane[2 * i + 1]);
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
