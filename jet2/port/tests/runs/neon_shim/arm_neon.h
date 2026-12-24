#pragma once
// A plain C++ model of the NEON intrinsics gxm/runs.cpp uses, so that its four-runs-at-a-time test runs on a PC
// (the brute force of test_runs.cpp holds for it as for the plain code). Little-endian lanes, as on the Cortex-A9.
// The estimate instruction is modelled exactly, which the real one is not: the margins do not rest on it.
#include <cmath>
#include <cstdint>
#include <cstring>

struct float32x4_t { float v[4]; };
struct uint32x4_t { uint32_t v[4]; };
struct uint32x2_t { uint32_t v[2]; };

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
inline float32x4_t vabsq_f32(float32x4_t a) { return neon_lanes<float32x4_t>([&](int i) { return std::fabs(a.v[i]); }); }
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
// VRSQRTE and VRSQRTS: the reciprocal square root estimate and its Newton step (3 - a b) / 2.
inline float32x4_t vrsqrteq_f32(float32x4_t a) { return neon_lanes<float32x4_t>([&](int i) { return 1.0f / std::sqrt(a.v[i]); }); }
inline float32x4_t vrsqrtsq_f32(float32x4_t a, float32x4_t b) { return neon_lanes<float32x4_t>([&](int i) { return (3.0f - a.v[i] * b.v[i]) * 0.5f; }); }
inline uint32x2_t vget_low_u32(uint32x4_t a) { return uint32x2_t{{a.v[0], a.v[1]}}; }
inline uint32x2_t vget_high_u32(uint32x4_t a) { return uint32x2_t{{a.v[2], a.v[3]}}; }
inline uint32x2_t vpadd_u32(uint32x2_t a, uint32x2_t b) { return uint32x2_t{{a.v[0] + a.v[1], b.v[0] + b.v[1]}}; }
inline uint32_t vget_lane_u32(uint32x2_t a, int lane) { return a.v[lane]; }
