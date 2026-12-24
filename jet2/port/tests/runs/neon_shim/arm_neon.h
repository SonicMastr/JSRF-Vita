#pragma once
// A plain C++ model of the NEON intrinsics gxm/runs.cpp uses, so that its four-runs-at-a-time test runs on a PC
// (the brute force of test_runs.cpp holds for it as for the plain code). Little-endian lanes, as on the Cortex-A9.
// The estimate instruction is modelled exactly, which the real one is not: the margins do not rest on it.
#include <cmath>
#include <cstdint>
#include <cstring>

struct float32x4_t { float v[4]; };
struct float32x2_t { float v[2]; };
struct uint32x4_t { uint32_t v[4]; };
struct uint32x2_t { uint32_t v[2]; };
struct uint8x8_t { uint8_t v[8]; };
struct uint16x8_t { uint16_t v[8]; };
struct uint16x4_t { uint16_t v[4]; };

template <class R, class F>
inline R neon_lanes(F of) {
    R r;
    for (int i = 0; i < 4; ++i) r.v[i] = of(i);
    return r;
}

inline float32x4_t vld1q_f32(const float* p) { float32x4_t r; std::memcpy(r.v, p, 16); return r; }
inline uint32x4_t vld1q_u32(const uint32_t* p) { uint32x4_t r; std::memcpy(r.v, p, 16); return r; }
inline float32x4_t vdupq_n_f32(float a) { return neon_lanes<float32x4_t>([&](int) { return a; }); }
inline float32x4_t vaddq_f32(float32x4_t a, float32x4_t b) { return neon_lanes<float32x4_t>([&](int i) { return a.v[i] + b.v[i]; }); }
inline float32x4_t vsubq_f32(float32x4_t a, float32x4_t b) { return neon_lanes<float32x4_t>([&](int i) { return a.v[i] - b.v[i]; }); }
inline float32x4_t vmulq_f32(float32x4_t a, float32x4_t b) { return neon_lanes<float32x4_t>([&](int i) { return a.v[i] * b.v[i]; }); }
inline float32x4_t vmulq_n_f32(float32x4_t a, float b) { return neon_lanes<float32x4_t>([&](int i) { return a.v[i] * b; }); }
// VMLA/VMLS on NEON are not fused.
inline float32x4_t vmlaq_f32(float32x4_t a, float32x4_t b, float32x4_t c) { return vaddq_f32(a, vmulq_f32(b, c)); }
inline float32x4_t vmlaq_n_f32(float32x4_t a, float32x4_t b, float c) { return vaddq_f32(a, vmulq_n_f32(b, c)); }
inline uint32x4_t vcltq_f32(float32x4_t a, float32x4_t b) { return neon_lanes<uint32x4_t>([&](int i) { return a.v[i] < b.v[i] ? ~0u : 0u; }); }
inline uint32x4_t vcgtq_f32(float32x4_t a, float32x4_t b) { return neon_lanes<uint32x4_t>([&](int i) { return a.v[i] > b.v[i] ? ~0u : 0u; }); }
inline uint32x4_t vcgeq_f32(float32x4_t a, float32x4_t b) { return neon_lanes<uint32x4_t>([&](int i) { return a.v[i] >= b.v[i] ? ~0u : 0u; }); }
inline uint32x4_t vandq_u32(uint32x4_t a, uint32x4_t b) { return neon_lanes<uint32x4_t>([&](int i) { return a.v[i] & b.v[i]; }); }
inline uint32x4_t vorrq_u32(uint32x4_t a, uint32x4_t b) { return neon_lanes<uint32x4_t>([&](int i) { return a.v[i] | b.v[i]; }); }
inline uint32x4_t vbicq_u32(uint32x4_t a, uint32x4_t b) { return neon_lanes<uint32x4_t>([&](int i) { return a.v[i] & ~b.v[i]; }); }
inline float32x4_t vbslq_f32(uint32x4_t mask, float32x4_t a, float32x4_t b) {
    return neon_lanes<float32x4_t>([&](int i) {
        uint32_t x, y;
        std::memcpy(&x, &a.v[i], 4);
        std::memcpy(&y, &b.v[i], 4);
        const uint32_t z = (x & mask.v[i]) | (y & ~mask.v[i]);
        float f;
        std::memcpy(&f, &z, 4);
        return f;
    });
}
inline uint8x8_t vld1_u8(const uint8_t* p) { uint8x8_t r; std::memcpy(r.v, p, 8); return r; }
inline uint16x8_t vaddl_u8(uint8x8_t a, uint8x8_t b) {
    uint16x8_t r;
    for (int i = 0; i < 8; ++i) r.v[i] = static_cast<uint16_t>(a.v[i] + b.v[i]);
    return r;
}
inline uint16x8_t vsubl_u8(uint8x8_t a, uint8x8_t b) {
    uint16x8_t r;
    for (int i = 0; i < 8; ++i) r.v[i] = static_cast<uint16_t>(a.v[i] - b.v[i]);   // modulo, as the instruction
    return r;
}
inline uint16x4_t vget_low_u16(uint16x8_t a) { return uint16x4_t{{a.v[0], a.v[1], a.v[2], a.v[3]}}; }
inline uint16x4_t vget_high_u16(uint16x8_t a) { return uint16x4_t{{a.v[4], a.v[5], a.v[6], a.v[7]}}; }
inline uint32x4_t vmovl_u16(uint16x4_t a) { return uint32x4_t{{a.v[0], a.v[1], a.v[2], a.v[3]}}; }
inline float32x4_t vcvtq_f32_u32(uint32x4_t a) { return neon_lanes<float32x4_t>([&](int i) { return static_cast<float>(a.v[i]); }); }
inline uint32x2_t vget_low_u32(uint32x4_t a) { return uint32x2_t{{a.v[0], a.v[1]}}; }
inline uint32x2_t vget_high_u32(uint32x4_t a) { return uint32x2_t{{a.v[2], a.v[3]}}; }
inline uint32x2_t vpadd_u32(uint32x2_t a, uint32x2_t b) { return uint32x2_t{{a.v[0] + a.v[1], b.v[0] + b.v[1]}}; }
inline uint32_t vget_lane_u32(uint32x2_t a, int lane) { return a.v[lane]; }

template <class R, class F>
inline R neon_pair(F of) {
    R r;
    for (int i = 0; i < 2; ++i) r.v[i] = of(i);
    return r;
}
inline float32x2_t vld1_f32(const float* p) { float32x2_t r; std::memcpy(r.v, p, 8); return r; }
inline uint32x2_t vld1_u32(const uint32_t* p) { uint32x2_t r; std::memcpy(r.v, p, 8); return r; }
inline void vst1q_f32(float* p, float32x4_t a) { std::memcpy(p, a.v, 16); }
inline void vst1_u32(uint32_t* p, uint32x2_t a) { std::memcpy(p, a.v, 8); }
inline float32x2_t vdup_n_f32(float a) { return float32x2_t{{a, a}}; }
inline uint32x2_t vdup_n_u32(uint32_t a) { return uint32x2_t{{a, a}}; }
inline float32x4_t vabsq_f32(float32x4_t a) { return neon_lanes<float32x4_t>([&](int i) { return std::fabs(a.v[i]); }); }
inline float32x4_t vmulq_lane_f32(float32x4_t a, float32x2_t b, int lane) { return vmulq_n_f32(a, b.v[lane]); }
inline float32x4_t vmlaq_lane_f32(float32x4_t a, float32x4_t b, float32x2_t c, int lane) { return vmlaq_n_f32(a, b, c.v[lane]); }
// (VMIN and VMAX of NEON give a NaN for a NaN; the values here are finite.)
inline float32x4_t vminq_f32(float32x4_t a, float32x4_t b) { return neon_lanes<float32x4_t>([&](int i) { return a.v[i] < b.v[i] ? a.v[i] : b.v[i]; }); }
inline float32x4_t vmaxq_f32(float32x4_t a, float32x4_t b) { return neon_lanes<float32x4_t>([&](int i) { return a.v[i] > b.v[i] ? a.v[i] : b.v[i]; }); }
inline float32x2_t vget_low_f32(float32x4_t a) { return float32x2_t{{a.v[0], a.v[1]}}; }
inline float32x2_t vget_high_f32(float32x4_t a) { return float32x2_t{{a.v[2], a.v[3]}}; }
inline float32x2_t vadd_f32(float32x2_t a, float32x2_t b) { return neon_pair<float32x2_t>([&](int i) { return a.v[i] + b.v[i]; }); }
inline float32x2_t vmul_n_f32(float32x2_t a, float b) { return neon_pair<float32x2_t>([&](int i) { return a.v[i] * b; }); }
inline float32x2_t vmul_lane_f32(float32x2_t a, float32x2_t b, int lane) { return vmul_n_f32(a, b.v[lane]); }
inline float32x2_t vmla_lane_f32(float32x2_t a, float32x2_t b, float32x2_t c, int lane) { return vadd_f32(a, vmul_n_f32(b, c.v[lane])); }
inline float32x2_t vmin_f32(float32x2_t a, float32x2_t b) { return neon_pair<float32x2_t>([&](int i) { return a.v[i] < b.v[i] ? a.v[i] : b.v[i]; }); }
inline float32x2_t vmax_f32(float32x2_t a, float32x2_t b) { return neon_pair<float32x2_t>([&](int i) { return a.v[i] > b.v[i] ? a.v[i] : b.v[i]; }); }
inline float32x2_t vpmin_f32(float32x2_t a, float32x2_t b) { return float32x2_t{{a.v[0] < a.v[1] ? a.v[0] : a.v[1], b.v[0] < b.v[1] ? b.v[0] : b.v[1]}}; }
inline uint32x2_t vpmax_u32(uint32x2_t a, uint32x2_t b) { return uint32x2_t{{a.v[0] > a.v[1] ? a.v[0] : a.v[1], b.v[0] > b.v[1] ? b.v[0] : b.v[1]}}; }
inline uint32x2_t vclt_f32(float32x2_t a, float32x2_t b) { return neon_pair<uint32x2_t>([&](int i) { return a.v[i] < b.v[i] ? ~0u : 0u; }); }
inline uint32x2_t vorr_u32(uint32x2_t a, uint32x2_t b) { return neon_pair<uint32x2_t>([&](int i) { return a.v[i] | b.v[i]; }); }
inline uint32x2_t vand_u32(uint32x2_t a, uint32x2_t b) { return neon_pair<uint32x2_t>([&](int i) { return a.v[i] & b.v[i]; }); }
inline uint32x2_t vshl_n_u32(uint32x2_t a, int n) { return neon_pair<uint32x2_t>([&](int i) { return a.v[i] << n; }); }
inline uint16x8_t vmovl_u8(uint8x8_t a) {
    uint16x8_t r;
    for (int i = 0; i < 8; ++i) r.v[i] = a.v[i];
    return r;
}
