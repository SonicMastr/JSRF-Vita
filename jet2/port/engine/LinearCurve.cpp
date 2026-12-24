// MUSASHI/LinearCurve.cpp's assembly functions (0x0015F3D0-0x0015FA20) in C++: the key access and interpolation of
// the curve objects (keys are 16 byte vectors), and the time stamp counter. Each comment gives the assembly's order
// of operations, which the C++ keeps.
//
// The keys and the output must be 16 byte aligned (MOVAPS). NEON flushes denormals to zero, unlike the game's SSE;
// curve data does not hold any.
#include "engine.h"

#if !defined(__i386__) && !defined(__x86_64__)
#include <chrono>
#endif

#include "MUSASHI/CManagerFactory.hpp"

JET2_ENGINE_BEGIN

// The address `bytes` past `base`, wrapping at 32 bits as the assembly's ADD and SUB do.
static inline BYTE * offsetAddress(const BYTE * base, uint32_t bytes) {
    return (BYTE *)((uintptr_t)base + bytes);
}

// Copies one 16 byte vector (MOVAPS load, MOVAPS store).
static inline void copyKey(float * out, const void * key) {
#if defined(__i386__) || defined(__x86_64__)
    _mm_store_ps(out, _mm_load_ps((const float *)key));
#else
    vst1q_f32(out, vld1q_f32((const float *)key));
#endif
}

// 0x0015F3D0. Makes `segment` the current one (its two end keys) unless keys->last <= segment (signed). A negative
// segment is not rejected.
void __fastcall SetCurrentSegment(CurveKeys * keys, int segment) {
    if (keys->last <= segment) {
        return;
    }
    const uint32_t stride = keys->stride;
    BYTE * key0 = offsetAddress(keys->first, (uint32_t)segment * stride);
    keys->key0 = key0;
    keys->key1 = offsetAddress(key0, stride);
}

// 0x0015F3F0. out = key0 + (key1 - key0) * t, all four lanes. Only the bit patterns of +0.0 and 1.0 copy an end key
// (-0.0 is computed).
void __fastcall InterpolateLinear(CurveKeys * keys, float * out, float t) {
    uint32_t bits;
    memcpy(&bits, &t, sizeof(bits));
    if (bits == 0) {
        copyKey(out, keys->key0);
        return;
    }
    if (bits == 0x3F800000) {
        copyKey(out, keys->key1);
        return;
    }
#if defined(__i386__) || defined(__x86_64__)
    const __m128 start = _mm_load_ps((const float *)keys->key0);
    const __m128 end = _mm_load_ps((const float *)keys->key1);
    const __m128 step = _mm_mul_ps(_mm_sub_ps(end, start), _mm_set1_ps(t));
    _mm_store_ps(out, _mm_add_ps(start, step));
#else
    const float32x4_t start = vld1q_f32((const float *)keys->key0);
    const float32x4_t end = vld1q_f32((const float *)keys->key1);
    const float32x4_t step = vmulq_n_f32(vsubq_f32(end, start), t);
    vst1q_f32(out, vaddq_f32(start, step));
#endif
}

// 0x0015F600. out = *src (16 bytes).
void __fastcall CopyVector16(float * out, const float * src) {
    copyKey(out, src);
}

// 0x0015F610. out = the last key, at first + last * stride.
void __fastcall CopyLastKey(float * out, CurveKeys * keys) {
    copyKey(out, offsetAddress(keys->first, (uint32_t)keys->last * keys->stride));
}

// 0x0015F630. Goes to a segment, which needs the two keys it lies between and one more on either side. Segment 0
// (tested first) has none before it and takes its own first key twice, segment last - 1 its second key; for a segment
// above that (signed) nothing changes.
void __fastcall SetCubicSegment(CurveKeys * keys, int segment) {
    const int lastSegment = (int)((uint32_t)keys->last - 1u);
    if (segment != 0 && lastSegment < segment) {
        return;
    }
    const uint32_t stride = keys->stride;
    BYTE * start = offsetAddress(keys->first, (uint32_t)segment * stride);
    BYTE * end = offsetAddress(start, stride);
    BYTE * before = offsetAddress(start, 0u - stride);
    BYTE * after = offsetAddress(end, stride);
    if (segment == 0) {
        before = start;
    } else if (segment == lastSegment) {
        after = end;
    }
    keys->key0 = before;
    keys->key1 = start;
    keys->key2 = end;
    keys->key3 = after;
}

// 0x0015F6B0. out = (key0 * w0 + key1 * w1) + (key2 * w2 + key3 * w3), all four lanes, where w0..w3 are entry
// trunc(255 * t) of the weight table. (The assembly's PREFETCHNTA of out is only a hint.)
void __fastcall InterpolateCubic(CurveKeys * keys, float * out, float t) {
    // CVTTSS2SI gives 0x80000000 for NaN and out of range values; SHL 4 then wraps that to offset 0.
    const float position = 255.0f * t;
    int index = INT32_MIN;
    if (position >= -2147483648.0f && position < 2147483648.0f) {
        index = (int)position;
    }
    const float * weights = (const float *)offsetAddress((const BYTE *)keys->weights, (uint32_t)index << 4);
#if defined(__i386__) || defined(__x86_64__)
    const __m128 w0 = _mm_load1_ps(weights + 0);
    const __m128 w1 = _mm_load1_ps(weights + 1);
    const __m128 w2 = _mm_load1_ps(weights + 2);
    const __m128 w3 = _mm_load1_ps(weights + 3);
    const __m128 p0 = _mm_mul_ps(_mm_load_ps((const float *)keys->key0), w0);
    const __m128 p1 = _mm_mul_ps(_mm_load_ps((const float *)keys->key1), w1);
    const __m128 p2 = _mm_mul_ps(_mm_load_ps((const float *)keys->key2), w2);
    const __m128 p3 = _mm_mul_ps(_mm_load_ps((const float *)keys->key3), w3);
    _mm_store_ps(out, _mm_add_ps(_mm_add_ps(p0, p1), _mm_add_ps(p2, p3)));
#else
    const float32x4_t w = vld1q_f32(weights);
    const float32x4_t p0 = vmulq_lane_f32(vld1q_f32((const float *)keys->key0), vget_low_f32(w), 0);
    const float32x4_t p1 = vmulq_lane_f32(vld1q_f32((const float *)keys->key1), vget_low_f32(w), 1);
    const float32x4_t p2 = vmulq_lane_f32(vld1q_f32((const float *)keys->key2), vget_high_f32(w), 0);
    const float32x4_t p3 = vmulq_lane_f32(vld1q_f32((const float *)keys->key3), vget_high_f32(w), 1);
    vst1q_f32(out, vaddq_f32(vaddq_f32(p0, p1), vaddq_f32(p2, p3)));
#endif
}

// 0x0015FA20. The time stamp counter. Off x86 it is the monotonic clock counted at the Xbox CPU's 733.33 MHz (11/15
// of a tick per nanosecond); the game's one caller (JSRF/Event/ActMan.cpp) drops the value.
ULONGLONG __cdecl rdtsc() {
#if defined(__i386__) || defined(__x86_64__)
    return __builtin_ia32_rdtsc();
#else
    const uint64_t nanoseconds = (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    return nanoseconds / 15 * 11;
#endif
}

JET2_ENGINE_END
