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
