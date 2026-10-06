#pragma once
// Four floats, for game code the original wrote with packed SSE (spec M9-D5). This is the only file in game/ that may
// include an ISA header. Decompiled code keeps the original's order of operations lane by lane, and every operation
// here is one IEEE single-precision rounding per lane, so the result is bit-identical to the original's `mulps`,
// `addps` and `subps` whichever backend runs it:
//
//   SSE     x86 and x86-64 (_M_IX86 with /arch:SSE or above, _M_X64, __SSE__)
//   NEON    AArch64. ARMv7 NEON flushes denormals to zero, so ARMv7 uses it only when JSRF_FLOAT4_ARMV7_NEON is
//           defined (the portable check compiles it that way); otherwise ARMv7 runs the scalar backend on VFP.
//   scalar  everything else, or when JSRF_FLOAT4_SCALAR is defined. Float4Scalar is always available: it is the
//           reference the other backends are tested against (tests/game/test_float4.cpp).
//
// NaN payloads and signalling NaNs are outside the contract (M9-D6 g): SSE and NEON choose between two NaN operands
// differently.
#include <cfloat>
#include <cstring>

// Spec M9-D6 a: float arithmetic must round to float at every step. An x87 build (FLT_EVAL_METHOD 2, GCC's default
// for 32-bit x86) keeps excess precision and would not reproduce SSE results.
#if defined(FLT_EVAL_METHOD)
static_assert(FLT_EVAL_METHOD == 0, "game code needs float arithmetic evaluated in float (no x87 excess precision)");
#endif
#if defined(_M_IX86) && (!defined(_M_IX86_FP) || _M_IX86_FP < 1)
#error "game code needs SSE for float arithmetic on x86 (MSVC /arch:SSE or above)"
#endif

#if !defined(JSRF_FLOAT4_SCALAR)
#if defined(_M_IX86) || defined(_M_X64) || defined(__SSE__)
#define JSRF_FLOAT4_SSE 1
#include <xmmintrin.h>
#elif defined(__aarch64__) || (defined(__ARM_NEON) && defined(JSRF_FLOAT4_ARMV7_NEON))
#define JSRF_FLOAT4_NEON 1
#include <arm_neon.h>
#endif
#endif

namespace game {

// The reference backend: four floats and plain float arithmetic.
struct Float4Scalar {
    float v[4];

    static Float4Scalar load(const float* p) {
        Float4Scalar r;
        std::memcpy(r.v, p, sizeof r.v);
        return r;
    }
    void store(float* p) const { std::memcpy(p, v, sizeof v); }
    static Float4Scalar splat(float x) { return Float4Scalar{{x, x, x, x}}; }
    template <int Lane>
    float lane() const {
        static_assert(Lane >= 0 && Lane < 4, "a Float4 has lanes 0 to 3");
        return v[Lane];
    }

    friend Float4Scalar operator+(const Float4Scalar& a, const Float4Scalar& b) {
        return Float4Scalar{{a.v[0] + b.v[0], a.v[1] + b.v[1], a.v[2] + b.v[2], a.v[3] + b.v[3]}};
    }
    friend Float4Scalar operator-(const Float4Scalar& a, const Float4Scalar& b) {
        return Float4Scalar{{a.v[0] - b.v[0], a.v[1] - b.v[1], a.v[2] - b.v[2], a.v[3] - b.v[3]}};
    }
    friend Float4Scalar operator*(const Float4Scalar& a, const Float4Scalar& b) {
        return Float4Scalar{{a.v[0] * b.v[0], a.v[1] * b.v[1], a.v[2] * b.v[2], a.v[3] * b.v[3]}};
    }
};

#if defined(JSRF_FLOAT4_SSE)

// Parameters are const references: MSVC x86 cannot pass a class holding an __m128 by value (error C2719).
class Float4 {
  public:
    static Float4 load(const float* p) { return Float4(_mm_loadu_ps(p)); }
    void store(float* p) const { _mm_storeu_ps(p, v_); }
    static Float4 splat(float x) { return Float4(_mm_set1_ps(x)); }
    template <int Lane>
    float lane() const {
        static_assert(Lane >= 0 && Lane < 4, "a Float4 has lanes 0 to 3");
        return _mm_cvtss_f32(_mm_shuffle_ps(v_, v_, _MM_SHUFFLE(Lane, Lane, Lane, Lane)));
    }

    friend Float4 operator+(const Float4& a, const Float4& b) { return Float4(_mm_add_ps(a.v_, b.v_)); }
    friend Float4 operator-(const Float4& a, const Float4& b) { return Float4(_mm_sub_ps(a.v_, b.v_)); }
    friend Float4 operator*(const Float4& a, const Float4& b) { return Float4(_mm_mul_ps(a.v_, b.v_)); }

  private:
    explicit Float4(__m128 v) : v_(v) {}
    __m128 v_;
};
inline const char* float4_backend() {
    return "sse";
}

#elif defined(JSRF_FLOAT4_NEON)

class Float4 {
  public:
    static Float4 load(const float* p) { return Float4(vld1q_f32(p)); }
    void store(float* p) const { vst1q_f32(p, v_); }
    static Float4 splat(float x) { return Float4(vdupq_n_f32(x)); }
    template <int Lane>
    float lane() const {
        static_assert(Lane >= 0 && Lane < 4, "a Float4 has lanes 0 to 3");
        return vgetq_lane_f32(v_, Lane);
    }

    friend Float4 operator+(const Float4& a, const Float4& b) { return Float4(vaddq_f32(a.v_, b.v_)); }
    friend Float4 operator-(const Float4& a, const Float4& b) { return Float4(vsubq_f32(a.v_, b.v_)); }
    friend Float4 operator*(const Float4& a, const Float4& b) { return Float4(vmulq_f32(a.v_, b.v_)); }

  private:
    explicit Float4(float32x4_t v) : v_(v) {}
    float32x4_t v_;
};
inline const char* float4_backend() {
    return "neon";
}

#else

using Float4 = Float4Scalar;
inline const char* float4_backend() {
    return "scalar";
}

#endif

}  // namespace game
