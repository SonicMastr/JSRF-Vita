// Shared by the C++ versions of the engine's hand-written x86 functions (spec M28-D6).
//
// Each file of this folder defines, in C++, the functions that one unit of the decompilation has in x86 assembly
// (the build's copy of the unit keeps only their declarations: jet2/port/build/patch_source.py). The arithmetic keeps the
// assembly's order of operations, operation by operation, so on x86 the results are the assembly's bit for bit;
// jet2/port/asm_diff builds both for 32-bit x86 and compares them.
#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>

#if defined(__i386__) || defined(__x86_64__)
// (the intrinsics' aligned allocator is left out: the prelude says _WIN32 for the XDK's headers, and under that name
// mm_malloc.h wants Microsoft's _aligned_malloc)
#define __MM_MALLOC_H
#include <xmmintrin.h>
#else
#include <arm_neon.h>
#endif

// In the assembly tests the C++ versions live in a namespace, beside the original functions of the same names.
#ifdef JET2_ENGINE_TEST
#define JET2_ENGINE_BEGIN namespace engine_under_test {
#define JET2_ENGINE_END }
#else
#define JET2_ENGINE_BEGIN
#define JET2_ENGINE_END
#endif

namespace engine {

// RCPSS: an estimate of 1 / x with a relative error under 1.5 * 2^-12. On x86 it is the instruction (so the tests
// compare exactly); on ARM it is NEON's estimate (8 bits) with one Newton-Raphson step, which is within x86's error.
inline float reciprocal_estimate(float x) {
#if defined(__i386__) || defined(__x86_64__)
    return _mm_cvtss_f32(_mm_rcp_ss(_mm_set_ss(x)));
#else
    float32x2_t value = vdup_n_f32(x);
    float32x2_t estimate = vrecpe_f32(value);
    estimate = vmul_f32(estimate, vrecps_f32(value, estimate));
    return vget_lane_f32(estimate, 0);
#endif
}

// RSQRTSS: an estimate of 1 / sqrt(x) with the same error bound, made the same way.
inline float reciprocal_sqrt_estimate(float x) {
#if defined(__i386__) || defined(__x86_64__)
    return _mm_cvtss_f32(_mm_rsqrt_ss(_mm_set_ss(x)));
#else
    float32x2_t value = vdup_n_f32(x);
    float32x2_t estimate = vrsqrte_f32(value);
    // (estimate * estimate first: for x = 0 the estimate is infinite, and value * estimate would be 0 * infinity, a
    // NaN; VRSQRTS itself gives 1.5 for infinity and 0, so the result stays infinite as RSQRTSS's does)
    estimate = vmul_f32(estimate, vrsqrts_f32(vmul_f32(estimate, estimate), value));
    return vget_lane_f32(estimate, 0);
#endif
}

// CVTSS2SI's rounding for a value already known to fit an int: the current rounding mode (to nearest even unless the
// control word says otherwise), as lrintf does it. On ARM it is VCVTR, which also rounds in the control word's mode,
// without the call into the C library (the game calls rint from its innermost loops).
inline int32_t round_to_int32_in_range(float x) {
#if defined(__arm__)
    float bits;
    __asm__("vcvtr.s32.f32 %0, %1" : "=t"(bits) : "t"(x));
    int32_t result;
    memcpy(&result, &bits, sizeof result);
    return result;
#else
    return (int32_t)lrintf(x);
#endif
}

// The same for a double (FISTP of an x87 product).
inline int32_t round_to_int32_in_range(double x) {
#if defined(__arm__)
    float bits;
    __asm__("vcvtr.s32.f64 %0, %P1" : "=t"(bits) : "w"(x));
    int32_t result;
    memcpy(&result, &bits, sizeof result);
    return result;
#else
    return (int32_t)lrint(x);
#endif
}

}  // namespace engine
