#pragma once
// A plain C++ model of the few NEON intrinsics textures_convert_neon.cpp uses, so its index arithmetic can be tested
// on a PC. Little-endian lanes, as on the Cortex-A9. Not a substitute for running on ARM.
#include <stdint.h>
#include <string.h>

struct uint8x8_t { uint8_t v[8]; };
struct uint8x16_t { uint8_t v[16]; };
struct uint16x8_t { uint16_t v[8]; };
struct uint32x4_t { uint32_t v[4]; };
struct uint32x4x2_t { uint32x4_t val[2]; };
struct uint16x4_t { uint16_t v[4]; };
struct uint32x2_t { uint32_t v[2]; };
struct uint8x8x2_t { uint8x8_t val[2]; };
struct uint16x4x2_t { uint16x4_t val[2]; };
struct uint32x2x2_t { uint32x2_t val[2]; };
struct uint8x16x4_t { uint8x16_t val[4]; };

inline uint8x16_t vld1q_u8(const uint8_t* p) { uint8x16_t r; memcpy(r.v, p, 16); return r; }
inline void vst1q_u8(uint8_t* p, uint8x16_t a) { memcpy(p, a.v, 16); }
inline uint32x4_t vreinterpretq_u32_u8(uint8x16_t a) { uint32x4_t r; memcpy(r.v, a.v, 16); return r; }
inline uint8x16_t vreinterpretq_u8_u32(uint32x4_t a) { uint8x16_t r; memcpy(r.v, a.v, 16); return r; }

// VZIP.32: interleaves the two inputs; val[0] takes the low halves.
inline uint32x4x2_t vzipq_u32(uint32x4_t a, uint32x4_t b) {
    return {{{{a.v[0], b.v[0], a.v[1], b.v[1]}}, {{a.v[2], b.v[2], a.v[3], b.v[3]}}}};
}
// VUZP.32: val[0] the even lanes of a:b, val[1] the odd ones.
inline uint32x4x2_t vuzpq_u32(uint32x4_t a, uint32x4_t b) {
    return {{{{a.v[0], a.v[2], b.v[0], b.v[2]}}, {{a.v[1], a.v[3], b.v[1], b.v[3]}}}};
}

inline uint8x8_t vget_low_u8(uint8x16_t a) { uint8x8_t r; memcpy(r.v, a.v, 8); return r; }
inline uint8x8_t vget_high_u8(uint8x16_t a) { uint8x8_t r; memcpy(r.v, a.v + 8, 8); return r; }
inline uint8x16_t vcombine_u8(uint8x8_t a, uint8x8_t b) {
    uint8x16_t r;
    memcpy(r.v, a.v, 8);
    memcpy(r.v + 8, b.v, 8);
    return r;
}
inline uint16x8_t vaddl_u8(uint8x8_t a, uint8x8_t b) {
    uint16x8_t r;
    for (int i = 0; i < 8; ++i) r.v[i] = uint16_t(a.v[i] + b.v[i]);
    return r;
}
inline uint16x8_t vaddq_u16(uint16x8_t a, uint16x8_t b) {
    uint16x8_t r;
    for (int i = 0; i < 8; ++i) r.v[i] = uint16_t(a.v[i] + b.v[i]);
    return r;
}
// VRSHRN.I16: rounding shift right, narrowed to 8 bits.
inline uint8x8_t vrshrn_n_u16(uint16x8_t a, int shift) {
    uint8x8_t r;
    for (int i = 0; i < 8; ++i) r.v[i] = uint8_t((a.v[i] + (1 << (shift - 1))) >> shift);
    return r;
}

// The intrinsics of alpha_rows_neon.cpp and xbox_texels_neon.cpp.

// VLD4.8: 16 texels of 4 bytes, one channel a register.
inline uint8x16x4_t vld4q_u8(const uint8_t* p) {
    uint8x16x4_t r;
    for (int i = 0; i < 16; ++i)
        for (int c = 0; c < 4; ++c) r.val[c].v[i] = p[4 * i + c];
    return r;
}
inline uint8x16_t vdupq_n_u8(uint8_t a) { uint8x16_t r; memset(r.v, a, 16); return r; }
inline uint8x8_t vdup_n_u8(uint8_t a) { uint8x8_t r; memset(r.v, a, 8); return r; }
inline uint32x4_t vdupq_n_u32(uint32_t a) { return {{a, a, a, a}}; }
inline uint8x16_t vminq_u8(uint8x16_t a, uint8x16_t b) {
    for (int i = 0; i < 16; ++i) a.v[i] = a.v[i] < b.v[i] ? a.v[i] : b.v[i];
    return a;
}
inline uint8x8_t vmin_u8(uint8x8_t a, uint8x8_t b) {
    for (int i = 0; i < 8; ++i) a.v[i] = a.v[i] < b.v[i] ? a.v[i] : b.v[i];
    return a;
}
// VPMIN.U8: the smaller of each pair of a, then of b.
inline uint8x8_t vpmin_u8(uint8x8_t a, uint8x8_t b) {
    uint8x8_t r;
    for (int i = 0; i < 4; ++i) {
        r.v[i] = a.v[2 * i] < a.v[2 * i + 1] ? a.v[2 * i] : a.v[2 * i + 1];
        r.v[4 + i] = b.v[2 * i] < b.v[2 * i + 1] ? b.v[2 * i] : b.v[2 * i + 1];
    }
    return r;
}
inline uint8_t vget_lane_u8(uint8x8_t a, int lane) { return a.v[lane]; }
inline uint32_t vgetq_lane_u32(uint32x4_t a, int lane) { return a.v[lane]; }
inline uint8x16_t vceqq_u8(uint8x16_t a, uint8x16_t b) {
    for (int i = 0; i < 16; ++i) a.v[i] = a.v[i] == b.v[i] ? 0xFF : 0;
    return a;
}
inline uint8x16_t vsubq_u8(uint8x16_t a, uint8x16_t b) {
    for (int i = 0; i < 16; ++i) a.v[i] = uint8_t(a.v[i] - b.v[i]);
    return a;
}
inline uint16x8_t vpaddlq_u8(uint8x16_t a) {
    uint16x8_t r;
    for (int i = 0; i < 8; ++i) r.v[i] = uint16_t(a.v[2 * i] + a.v[2 * i + 1]);
    return r;
}
inline uint32x4_t vpaddlq_u16(uint16x8_t a) {
    uint32x4_t r;
    for (int i = 0; i < 4; ++i) r.v[i] = uint32_t(a.v[2 * i]) + a.v[2 * i + 1];
    return r;
}

inline uint8x8_t vorr_u8(uint8x8_t a, uint8x8_t b) {
    for (int i = 0; i < 8; ++i) a.v[i] |= b.v[i];
    return a;
}
inline uint8x8_t vand_u8(uint8x8_t a, uint8x8_t b) {
    for (int i = 0; i < 8; ++i) a.v[i] &= b.v[i];
    return a;
}
inline uint8x8_t vshl_n_u8(uint8x8_t a, int shift) {
    for (int i = 0; i < 8; ++i) a.v[i] = uint8_t(a.v[i] << shift);
    return a;
}
inline uint8x8_t vshr_n_u8(uint8x8_t a, int shift) {
    for (int i = 0; i < 8; ++i) a.v[i] = uint8_t(a.v[i] >> shift);
    return a;
}
inline uint8x8_t vtst_u8(uint8x8_t a, uint8x8_t b) {
    for (int i = 0; i < 8; ++i) a.v[i] = (a.v[i] & b.v[i]) ? 0xFF : 0;
    return a;
}
inline uint8x8_t vmovn_u16(uint16x8_t a) {
    uint8x8_t r;
    for (int i = 0; i < 8; ++i) r.v[i] = uint8_t(a.v[i]);
    return r;
}
inline uint8x8_t vshrn_n_u16(uint16x8_t a, int shift) {
    uint8x8_t r;
    for (int i = 0; i < 8; ++i) r.v[i] = uint8_t(a.v[i] >> shift);
    return r;
}
inline uint8x8x2_t vzip_u8(uint8x8_t a, uint8x8_t b) {
    uint8x8x2_t r;
    for (int i = 0; i < 4; ++i) {
        r.val[0].v[2 * i] = a.v[i];
        r.val[0].v[2 * i + 1] = b.v[i];
        r.val[1].v[2 * i] = a.v[4 + i];
        r.val[1].v[2 * i + 1] = b.v[4 + i];
    }
    return r;
}
inline uint16x4x2_t vzip_u16(uint16x4_t a, uint16x4_t b) {
    return {{{{a.v[0], b.v[0], a.v[1], b.v[1]}}, {{a.v[2], b.v[2], a.v[3], b.v[3]}}}};
}
inline uint32x2x2_t vuzp_u32(uint32x2_t a, uint32x2_t b) { return {{{{a.v[0], b.v[0]}}, {{a.v[1], b.v[1]}}}}; }
inline uint16x4_t vreinterpret_u16_u8(uint8x8_t a) { uint16x4_t r; memcpy(r.v, a.v, 8); return r; }
inline uint16x4_t vreinterpret_u16_u32(uint32x2_t a) { uint16x4_t r; memcpy(r.v, a.v, 8); return r; }
inline uint32x4_t vreinterpretq_u32_u16(uint16x8_t a) { uint32x4_t r; memcpy(r.v, a.v, 16); return r; }
inline uint16x8_t vcombine_u16(uint16x4_t a, uint16x4_t b) {
    uint16x8_t r;
    memcpy(r.v, a.v, 8);
    memcpy(r.v + 4, b.v, 8);
    return r;
}
inline uint32x4_t vcombine_u32(uint32x2_t a, uint32x2_t b) { return {{a.v[0], a.v[1], b.v[0], b.v[1]}}; }
inline uint32x2_t vget_low_u32(uint32x4_t a) { return {{a.v[0], a.v[1]}}; }
inline uint32x2_t vget_high_u32(uint32x4_t a) { return {{a.v[2], a.v[3]}}; }
inline uint32x4_t vorrq_u32(uint32x4_t a, uint32x4_t b) {
    for (int i = 0; i < 4; ++i) a.v[i] |= b.v[i];
    return a;
}
inline uint16x8_t vld1q_u16(const uint16_t* p) { uint16x8_t r; memcpy(r.v, p, 16); return r; }
inline void vst1q_u16(uint16_t* p, uint16x8_t a) { memcpy(p, a.v, 16); }
inline uint32x4_t vld1q_u32(const uint32_t* p) { uint32x4_t r; memcpy(r.v, p, 16); return r; }
inline void vst1q_u32(uint32_t* p, uint32x4_t a) { memcpy(p, a.v, 16); }

struct uint16x8x4_t { uint16x8_t val[4]; };
inline uint16x8x4_t vld4q_u16(const uint16_t* p) {
    uint16x8x4_t r;
    for (int i = 0; i < 8; ++i)
        for (int part = 0; part < 4; ++part) r.val[part].v[i] = p[4 * i + part];
    return r;
}
inline uint16x8_t vdupq_n_u16(uint16_t a) { return {{a, a, a, a, a, a, a, a}}; }
inline uint16x8_t vandq_u16(uint16x8_t a, uint16x8_t b) {
    for (int i = 0; i < 8; ++i) a.v[i] = static_cast<uint16_t>(a.v[i] & b.v[i]);
    return a;
}
inline uint16x8_t vorrq_u16(uint16x8_t a, uint16x8_t b) {
    for (int i = 0; i < 8; ++i) a.v[i] = static_cast<uint16_t>(a.v[i] | b.v[i]);
    return a;
}
inline uint16x8_t vbicq_u16(uint16x8_t a, uint16x8_t b) {
    for (int i = 0; i < 8; ++i) a.v[i] = static_cast<uint16_t>(a.v[i] & ~b.v[i]);
    return a;
}
inline uint16x8_t vshrq_n_u16(uint16x8_t a, int shift) {
    for (int i = 0; i < 8; ++i) a.v[i] = static_cast<uint16_t>(a.v[i] >> shift);
    return a;
}
inline uint16x8_t vcgtq_u16(uint16x8_t a, uint16x8_t b) {
    for (int i = 0; i < 8; ++i) a.v[i] = a.v[i] > b.v[i] ? 0xFFFF : 0;
    return a;
}
inline uint32x2_t vorr_u32(uint32x2_t a, uint32x2_t b) { return {{a.v[0] | b.v[0], a.v[1] | b.v[1]}}; }
inline uint32_t vget_lane_u32(uint32x2_t a, int lane) { return a.v[lane]; }

// The intrinsics of vertex_layout_neon.cpp.
struct float32x4_t { float v[4]; };
struct float32x2_t { float v[2]; };

inline float32x4_t vld1q_f32(const float* p) { float32x4_t r; memcpy(r.v, p, 16); return r; }
inline float32x2_t vget_low_f32(float32x4_t a) { return {{a.v[0], a.v[1]}}; }
inline void vst1q_f32(float* p, float32x4_t a) { memcpy(p, a.v, 16); }
inline void vst1_f32(float* p, float32x2_t a) { memcpy(p, a.v, 8); }
inline void vst1q_lane_f32(float* p, float32x4_t a, int lane) { memcpy(p, a.v + lane, 4); }
inline float32x4_t vdupq_n_f32(float a) { return {{a, a, a, a}}; }
inline float32x4_t vmulq_n_f32(float32x4_t a, float b) {
    for (int i = 0; i < 4; ++i) a.v[i] *= b;
    return a;
}
inline float32x4_t vaddq_f32(float32x4_t a, float32x4_t b) {
    for (int i = 0; i < 4; ++i) a.v[i] += b.v[i];
    return a;
}
// VCVT.U32.F32: toward zero, saturating; NaN gives 0.
inline uint32x4_t vcvtq_u32_f32(float32x4_t a) {
    uint32x4_t r;
    for (int i = 0; i < 4; ++i)
        r.v[i] = !(a.v[i] > 0) ? 0u : a.v[i] >= 4294967296.0f ? 0xFFFFFFFFu : static_cast<uint32_t>(a.v[i]);
    return r;
}
inline uint16x4_t vqmovn_u32(uint32x4_t a) {
    uint16x4_t r;
    for (int i = 0; i < 4; ++i) r.v[i] = a.v[i] > 0xFFFF ? 0xFFFF : uint16_t(a.v[i]);
    return r;
}
inline uint8x8_t vqmovn_u16(uint16x8_t a) {
    uint8x8_t r;
    for (int i = 0; i < 8; ++i) r.v[i] = a.v[i] > 0xFF ? 0xFF : uint8_t(a.v[i]);
    return r;
}
inline uint32x2_t vreinterpret_u32_u8(uint8x8_t a) { uint32x2_t r; memcpy(r.v, a.v, 8); return r; }
inline void vst1_lane_u32(uint32_t* p, uint32x2_t a, int lane) { memcpy(p, a.v + lane, 4); }
