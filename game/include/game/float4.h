#pragma once
#include "game/sse_arithmetic.h"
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
// M15-D13 adds SSE NaN priority and invalid-result bits to ordinary arithmetic on scalar and NEON backends. The SSE
// backend needs the priority too: a compiler may swap the operands of a commutative ADDPS or MULPS, which changes
// which NaN comes out when both are NaN (2026-10-18, notes/2026-10-18-recomp-table-coverage.md, "The stage route").
// Estimate NaN payloads remain outside M9-D6 g's base contract unless a captured profile supplies their bits.
//
// Float4Unchecked (spec M18-D8, the matrix fast path) is Float4's arithmetic without that NaN rule, for code that
// tests its results for NaN once instead of after every operation; it is defined, and its exactness argued, below.
//
// A captured SSE profile (M15-D12) makes non-SSE estimates reproduce the reference PC exactly. Without it,
// estimates (spec M10-D1) are the one operation whose bits differ between backends: the reciprocal and the reciprocal
// square root are the target's fastest instruction, held to x86's accuracy, a relative error of at most 1.5 * 2^-12.
// SSE runs RCPPS/RSQRTPS, so the hybrid host and a native x86 build give the original's exact bits on the same CPU
// (the tables differ between Intel and AMD). NEON refines its 8-bit FRECPE/FRSQRTE with one Newton step. The scalar
// backend divides exactly. Special values follow x86: 1/+-0 = +-inf, 1/+-inf = +-0, rsqrt(+-0) = +-inf,
// rsqrt(x < 0) = NaN, rsqrt(+inf) = +0. Outside the contract: denormal inputs, and finite inputs above 2^126 in
// magnitude, whose reciprocal (and NEON's Newton term y*y for the rsqrt) is denormal: RCPSS flushes it to zero, the
// scalar backend keeps it, AArch64's FRECPE returns a denormal estimate, and ARMv7 NEON flushes y*y, which leaves
// its rsqrt 1.5 times too large. The game's values (squared lengths) stay far below.
#include <cfloat>
#include <cmath>
#include <cstring>
#if defined(JSRF_SSE_ESTIMATE_PROFILE)
#include "sse_estimates.h"
#include JSRF_SSE_ESTIMATE_PROFILE
#endif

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

#if defined(JSRF_SSE_ESTIMATE_PROFILE)
namespace detail {
inline float profiled_estimate(float x, bool root) {
    uint32_t input;
    std::memcpy(&input, &x, sizeof input);
    const uint32_t result = root ? sse_rsqrt_bits(input, kSseRsqrtProfile)
                                 : sse_reciprocal_bits(input, kSseReciprocalProfile);
    float y;
    std::memcpy(&y, &result, sizeof y);
    return y;
}
}  // namespace detail
#endif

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
        return Float4Scalar{{sse_add(a.v[0], b.v[0]), sse_add(a.v[1], b.v[1]),
                             sse_add(a.v[2], b.v[2]), sse_add(a.v[3], b.v[3])}};
    }
    friend Float4Scalar operator-(const Float4Scalar& a, const Float4Scalar& b) {
        return Float4Scalar{{sse_subtract(a.v[0], b.v[0]), sse_subtract(a.v[1], b.v[1]),
                             sse_subtract(a.v[2], b.v[2]), sse_subtract(a.v[3], b.v[3])}};
    }
    friend Float4Scalar operator*(const Float4Scalar& a, const Float4Scalar& b) {
        return Float4Scalar{{sse_multiply(a.v[0], b.v[0]), sse_multiply(a.v[1], b.v[1]),
                             sse_multiply(a.v[2], b.v[2]), sse_multiply(a.v[3], b.v[3])}};
    }

    // Lanes I0..I3 of this one: SHUFPS of a register with itself (spec M10-D5).
    template <int I0, int I1, int I2, int I3>
    Float4Scalar shuffle() const {
        static_assert(I0 >= 0 && I0 < 4 && I1 >= 0 && I1 < 4 && I2 >= 0 && I2 < 4 && I3 >= 0 && I3 < 4, "lanes 0 to 3");
        return Float4Scalar{{v[I0], v[I1], v[I2], v[I3]}};
    }
    // Lane 0 replaced by x, lanes 1-3 kept: MOVSS from a register (spec M10-D5).
    Float4Scalar with_lane0(float x) const { return Float4Scalar{{x, v[1], v[2], v[3]}}; }

    // Exact values by default; the captured PC estimates when M15-D12 supplies a profile.
    Float4Scalar reciprocal_estimate() const {
#if defined(JSRF_SSE_ESTIMATE_PROFILE)
        return Float4Scalar{{detail::profiled_estimate(v[0], false), detail::profiled_estimate(v[1], false),
                             detail::profiled_estimate(v[2], false), detail::profiled_estimate(v[3], false)}};
#else
        return Float4Scalar{{1.0f / v[0], 1.0f / v[1], 1.0f / v[2], 1.0f / v[3]}};
#endif
    }
    Float4Scalar rsqrt_estimate() const {
#if defined(JSRF_SSE_ESTIMATE_PROFILE)
        return Float4Scalar{{detail::profiled_estimate(v[0], true), detail::profiled_estimate(v[1], true),
                             detail::profiled_estimate(v[2], true), detail::profiled_estimate(v[3], true)}};
#else
        return Float4Scalar{{1.0f / std::sqrt(v[0]), 1.0f / std::sqrt(v[1]), 1.0f / std::sqrt(v[2]),
                             1.0f / std::sqrt(v[3])}};
#endif
    }
};

// Float4Scalar without SSE's NaN rule: plain float arithmetic per lane, the host's IEEE result (spec M18-D8; the
// argument is at Float4Unchecked below). It is the scalar backend's Float4Unchecked, and on every target the reference
// the unchecked backends are tested against. Lanes are read and written as floats, not through memcpy as Float4Scalar
// does, so a compiler keeps them in floating-point registers: a float load or store copies every value exactly but a
// signalling NaN, and a NaN input makes a NaN result, which sends the code back to Float4Scalar's exact path.
struct Float4ScalarUnchecked {
    float v[4];

    // `p` must be a multiple of 4: ARMv7 compiles these float loads and stores to VLDR and VSTR, which fault on any
    // other address whatever SCTLR.A says (Float4Scalar's memcpy does not). Memory the original reads with MOVUPS, at
    // any alignment, is copied out first (game/src/matrix/rows.h, row_any_alignment).
    static Float4ScalarUnchecked load(const float* p) { return Float4ScalarUnchecked{{p[0], p[1], p[2], p[3]}}; }
    // GCC's ARMv7 vectorizer merges these four stores into one NEON store of a register it builds on the stack, so
    // game/CMakeLists.txt compiles the matrix files without it there (spec M18-D8).
    void store(float* p) const {
        p[0] = v[0];
        p[1] = v[1];
        p[2] = v[2];
        p[3] = v[3];
    }
    static Float4ScalarUnchecked splat(float x) { return Float4ScalarUnchecked{{x, x, x, x}}; }
    template <int Lane>
    float lane() const {
        static_assert(Lane >= 0 && Lane < 4, "a Float4 has lanes 0 to 3");
        return v[Lane];
    }

    friend Float4ScalarUnchecked operator+(const Float4ScalarUnchecked& a, const Float4ScalarUnchecked& b) {
        return Float4ScalarUnchecked{{a.v[0] + b.v[0], a.v[1] + b.v[1], a.v[2] + b.v[2], a.v[3] + b.v[3]}};
    }
    friend Float4ScalarUnchecked operator-(const Float4ScalarUnchecked& a, const Float4ScalarUnchecked& b) {
        return Float4ScalarUnchecked{{a.v[0] - b.v[0], a.v[1] - b.v[1], a.v[2] - b.v[2], a.v[3] - b.v[3]}};
    }
    friend Float4ScalarUnchecked operator*(const Float4ScalarUnchecked& a, const Float4ScalarUnchecked& b) {
        return Float4ScalarUnchecked{{a.v[0] * b.v[0], a.v[1] * b.v[1], a.v[2] * b.v[2], a.v[3] * b.v[3]}};
    }

    // Whether any lane (or any of lanes 0-2, the x, y and z a Vector3 keeps) is NaN. The test is on the bits, so it
    // raises no floating-point flag; `|`, not `||`, makes it one branch after the integer tests. A lane the caller
    // neither tests nor stores is dead, and the compiler drops its arithmetic.
    bool has_nan() const { return (int(is_nan(v[0])) | int(is_nan(v[1])) | int(is_nan(v[2])) | int(is_nan(v[3]))) != 0; }
    bool has_nan_xyz() const { return (int(is_nan(v[0])) | int(is_nan(v[1])) | int(is_nan(v[2]))) != 0; }

    // The same four lanes as a Float4Scalar, to compute again with SSE's NaN rule.
    Float4Scalar checked() const { return Float4Scalar{{v[0], v[1], v[2], v[3]}}; }

  private:
    static bool is_nan(float x) { return detail::float_is_nan_bits(detail::float_bits(x)); }
};

#if defined(JSRF_FLOAT4_SSE)

class Float4Unchecked;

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

    friend Float4 operator+(const Float4& a, const Float4& b) { return arithmetic_result(_mm_add_ps(a.v_, b.v_), a, b); }
    friend Float4 operator-(const Float4& a, const Float4& b) { return arithmetic_result(_mm_sub_ps(a.v_, b.v_), a, b); }
    friend Float4 operator*(const Float4& a, const Float4& b) { return arithmetic_result(_mm_mul_ps(a.v_, b.v_), a, b); }

    template <int I0, int I1, int I2, int I3>
    Float4 shuffle() const {
        static_assert(I0 >= 0 && I0 < 4 && I1 >= 0 && I1 < 4 && I2 >= 0 && I2 < 4 && I3 >= 0 && I3 < 4, "lanes 0 to 3");
        return Float4(_mm_shuffle_ps(v_, v_, _MM_SHUFFLE(I3, I2, I1, I0)));
    }
    Float4 with_lane0(float x) const { return Float4(_mm_move_ss(v_, _mm_set_ss(x))); }

    Float4 reciprocal_estimate() const { return Float4(_mm_rcp_ps(v_)); }
    Float4 rsqrt_estimate() const { return Float4(_mm_rsqrt_ps(v_)); }

  private:
    // The hardware's lanes, with each NaN lane chosen again by SSE's rule for `a op b` (the destination's NaN, then the
    // source's, then FP indefinite: detail::sse_arithmetic_result). The instruction gives that only when it was emitted
    // as `op a, b`; MSVC emitted matrix::transform_vector's splat(x) * row as MULPS row, splat(x). CMPUNORDPS and
    // MOVMSKPS find the NaN lanes (a quiet compare, and arithmetic never returns a signalling NaN), so a vector with no
    // NaN costs one test.
    static Float4 arithmetic_result(__m128 value, const Float4& a, const Float4& b) {
        if (_mm_movemask_ps(_mm_cmpunord_ps(value, value)) == 0) return Float4(value);
        float result[4], first[4], second[4];
        _mm_storeu_ps(result, value);
        a.store(first);
        b.store(second);
        for (unsigned lane = 0; lane < 4; ++lane)
            result[lane] = detail::sse_arithmetic_result(result[lane], first[lane], second[lane]);
        return load(result);
    }
    friend class Float4Unchecked;   // checked() builds a Float4 from its register
    explicit Float4(__m128 v) : v_(v) {}
    __m128 v_;
};

// ADDPS, SUBPS and MULPS as the hardware gives them, with no NaN lane chosen again (spec M18-D8; the argument is at
// the end of this file).
class Float4Unchecked {
  public:
    static Float4Unchecked load(const float* p) { return Float4Unchecked(_mm_loadu_ps(p)); }
    void store(float* p) const { _mm_storeu_ps(p, v_); }
    static Float4Unchecked splat(float x) { return Float4Unchecked(_mm_set1_ps(x)); }
    template <int Lane>
    float lane() const {
        static_assert(Lane >= 0 && Lane < 4, "a Float4 has lanes 0 to 3");
        return _mm_cvtss_f32(_mm_shuffle_ps(v_, v_, _MM_SHUFFLE(Lane, Lane, Lane, Lane)));
    }

    friend Float4Unchecked operator+(const Float4Unchecked& a, const Float4Unchecked& b) {
        return Float4Unchecked(_mm_add_ps(a.v_, b.v_));
    }
    friend Float4Unchecked operator-(const Float4Unchecked& a, const Float4Unchecked& b) {
        return Float4Unchecked(_mm_sub_ps(a.v_, b.v_));
    }
    friend Float4Unchecked operator*(const Float4Unchecked& a, const Float4Unchecked& b) {
        return Float4Unchecked(_mm_mul_ps(a.v_, b.v_));
    }

    // CMPUNORDPS of the value with itself marks the NaN lanes and MOVMSKPS gathers the marks, bit i for lane i. The
    // compare is quiet: it raises no flag for a quiet NaN, and arithmetic never returns a signalling one.
    bool has_nan() const { return _mm_movemask_ps(_mm_cmpunord_ps(v_, v_)) != 0; }
    bool has_nan_xyz() const { return (_mm_movemask_ps(_mm_cmpunord_ps(v_, v_)) & 7) != 0; }

    Float4 checked() const { return Float4(v_); }

  private:
    explicit Float4Unchecked(__m128 v) : v_(v) {}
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

    friend Float4 operator+(const Float4& a, const Float4& b) { return arithmetic_result(vaddq_f32(a.v_, b.v_), a, b); }
    friend Float4 operator-(const Float4& a, const Float4& b) { return arithmetic_result(vsubq_f32(a.v_, b.v_), a, b); }
    friend Float4 operator*(const Float4& a, const Float4& b) { return arithmetic_result(vmulq_f32(a.v_, b.v_), a, b); }

    template <int I0, int I1, int I2, int I3>
    Float4 shuffle() const {
        static_assert(I0 >= 0 && I0 < 4 && I1 >= 0 && I1 < 4 && I2 >= 0 && I2 < 4 && I3 >= 0 && I3 < 4, "lanes 0 to 3");
        float32x4_t r = vdupq_n_f32(vgetq_lane_f32(v_, I0));
        r = vsetq_lane_f32(vgetq_lane_f32(v_, I1), r, 1);
        r = vsetq_lane_f32(vgetq_lane_f32(v_, I2), r, 2);
        return Float4(vsetq_lane_f32(vgetq_lane_f32(v_, I3), r, 3));
    }
    Float4 with_lane0(float x) const { return Float4(vsetq_lane_f32(x, v_, 0)); }

    // One Newton step after the 8-bit estimate. FRECPS(x, y) = 2 - x*y and FRSQRTS(x, y*y) = (3 - x*y*y) / 2 define
    // 0 * inf as 2 and 1.5, so zero and infinity come out as on x86.
    Float4 reciprocal_estimate() const {
#if defined(JSRF_SSE_ESTIMATE_PROFILE)
        float values[4];
        vst1q_f32(values, v_);
        Float4Scalar::load(values).reciprocal_estimate().store(values);
        return load(values);
#else
        const float32x4_t y = vrecpeq_f32(v_);
        return Float4(vmulq_f32(y, vrecpsq_f32(v_, y)));
#endif
    }
    Float4 rsqrt_estimate() const {
#if defined(JSRF_SSE_ESTIMATE_PROFILE)
        float values[4];
        vst1q_f32(values, v_);
        Float4Scalar::load(values).rsqrt_estimate().store(values);
        return load(values);
#else
        const float32x4_t y = vrsqrteq_f32(v_);
        return Float4(vmulq_f32(y, vrsqrtsq_f32(v_, vmulq_f32(y, y))));
#endif
    }

  private:
    static Float4 arithmetic_result(float32x4_t value, const Float4& a, const Float4& b) {
        // M15-D13: NEON's invalid result is positive default NaN. Keep ordinary vectors
        // in registers; only NaN lanes need SSE operand selection / negative indefinite.
        const uint32x4_t nan = vmvnq_u32(vceqq_f32(value, value));
        if ((vgetq_lane_u32(nan, 0) | vgetq_lane_u32(nan, 1) |
             vgetq_lane_u32(nan, 2) | vgetq_lane_u32(nan, 3)) == 0) return Float4(value);
        float result[4], first[4], second[4];
        vst1q_f32(result, value);
        a.store(first);
        b.store(second);
        for (unsigned lane = 0; lane < 4; ++lane)
            result[lane] = detail::sse_arithmetic_result(result[lane], first[lane], second[lane]);
        return load(result);
    }
    friend class Float4Unchecked;   // checked() builds a Float4 from its register
    explicit Float4(float32x4_t v) : v_(v) {}
    float32x4_t v_;
};

// VADD, VSUB and VMUL (FADD, FSUB, FMUL on AArch64) as the hardware gives them, with no NaN lane chosen again (spec
// M18-D8; the argument is at the end of this file).
class Float4Unchecked {
  public:
    static Float4Unchecked load(const float* p) { return Float4Unchecked(vld1q_f32(p)); }
    void store(float* p) const { vst1q_f32(p, v_); }
    static Float4Unchecked splat(float x) { return Float4Unchecked(vdupq_n_f32(x)); }
    template <int Lane>
    float lane() const {
        static_assert(Lane >= 0 && Lane < 4, "a Float4 has lanes 0 to 3");
        return vgetq_lane_f32(v_, Lane);
    }

    friend Float4Unchecked operator+(const Float4Unchecked& a, const Float4Unchecked& b) {
        return Float4Unchecked(vaddq_f32(a.v_, b.v_));
    }
    friend Float4Unchecked operator-(const Float4Unchecked& a, const Float4Unchecked& b) {
        return Float4Unchecked(vsubq_f32(a.v_, b.v_));
    }
    friend Float4Unchecked operator*(const Float4Unchecked& a, const Float4Unchecked& b) {
        return Float4Unchecked(vmulq_f32(a.v_, b.v_));
    }

    // A lane equals itself unless it is NaN (a quiet compare, as Float4's arithmetic_result makes it).
    bool has_nan() const {
        const uint32x4_t nan = vmvnq_u32(vceqq_f32(v_, v_));
        return (vgetq_lane_u32(nan, 0) | vgetq_lane_u32(nan, 1) | vgetq_lane_u32(nan, 2) | vgetq_lane_u32(nan, 3)) != 0;
    }
    bool has_nan_xyz() const {
        const uint32x4_t nan = vmvnq_u32(vceqq_f32(v_, v_));
        return (vgetq_lane_u32(nan, 0) | vgetq_lane_u32(nan, 1) | vgetq_lane_u32(nan, 2)) != 0;
    }

    Float4 checked() const { return Float4(v_); }

  private:
    explicit Float4Unchecked(float32x4_t v) : v_(v) {}
    float32x4_t v_;
};

inline const char* float4_backend() {
    return "neon";
}

#else

using Float4 = Float4Scalar;
using Float4Unchecked = Float4ScalarUnchecked;
inline const char* float4_backend() {
    return "scalar";
}

#endif

// Why Float4Unchecked gives Float4's result (spec M18-D8, the matrix fast path). Float4's arithmetic is the host's
// IEEE operation followed by SSE's NaN rule (M15-D13), and the rule changes a lane only when the operation's result is
// NaN. Addition, subtraction and multiplication return NaN whenever an operand is NaN. So in an expression of those
// three, a lane whose final result is not NaN had no NaN anywhere on its way: every operation leading to it returned a
// number, the rule changed none of them, and Float4Unchecked's lane is Float4's bit for bit (the same operations on
// the same operands, so the same rounding, signed zeros, infinities and denormals). Hence the pattern:
//
//   compute the expression with Float4Unchecked; test every lane the code keeps with has_nan (or has_nan_xyz);
//   no NaN: keep it. A NaN: compute the expression again with Float4 from the same inputs, and keep that.
//
// The second computation must read the same inputs as the first, so nothing the expression reads may be stored to
// in between; and only add, subtract and multiply may lie between the inputs and the tested lanes (an estimate, a
// compare or a bit operation in the middle needs its own argument). The test raises no floating-point flag, and the
// recomputation repeats operations already done, so the sticky flags the hybrid host's MXCSR collects are those of
// the per-operation path.

// One-lane estimates (spec M10-D1): RCPSS and RSQRTSS on SSE, lane 0 of the Float4 estimate elsewhere.
inline float reciprocal_estimate(float x) {
#if defined(JSRF_FLOAT4_SSE)
    return _mm_cvtss_f32(_mm_rcp_ss(_mm_set_ss(x)));
#else
    return Float4::splat(x).reciprocal_estimate().lane<0>();
#endif
}
inline float rsqrt_estimate(float x) {
#if defined(JSRF_FLOAT4_SSE)
    return _mm_cvtss_f32(_mm_rsqrt_ss(_mm_set_ss(x)));
#else
    return Float4::splat(x).rsqrt_estimate().lane<0>();
#endif
}

}  // namespace game
