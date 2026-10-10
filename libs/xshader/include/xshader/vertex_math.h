#pragma once
// The NV2A's per-value arithmetic rules (facts note §4), shared by the decoder, the one-vertex reference interpreter
// (interpreter.cpp), batch interpreter (batch.cpp) and native kernels, so these paths cannot drift apart in how they
// compute a single value.
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

#include "xshader.h"

namespace xshader::detail {

// Relative native reads retain the interpreter's c[-96..95] bounds and
// zero-vector result outside that range (M3b facts section 4).
inline float native_constant(const float (&constants)[192][4], int slot, size_t component) {
    return slot >= 0 && slot < 192 ? constants[slot][component] : 0.0f;
}

// Which sources each MAC op reads (facts §3 "Opcode operands", xemu mac_opcode_params[]). Every non-NOP MAC reads A;
// ADD reads A and C, not B. Every non-NOP ILU reads C.
inline bool mac_reads_b(MacOp op) {
    switch (op) {
    case MacOp::Mul: case MacOp::Mad: case MacOp::Dp3: case MacOp::Dph: case MacOp::Dp4: case MacOp::Dst:
    case MacOp::Min: case MacOp::Max: case MacOp::Slt: case MacOp::Sge:
        return true;
    default:
        return false;
    }
}
inline bool mac_reads_c(MacOp op) {
    return op == MacOp::Add || op == MacOp::Mad;
}

// Every decoded opcode is implemented. Keep diagnostics for manually built
// malformed programs; decode already rejects these encodings (facts §3).
inline const char* unimplemented_name(MacOp op) {
    return unsigned(op) > unsigned(MacOp::Arl) ? "invalid MAC" : nullptr;
}
inline const char* unimplemented_name(IluOp op) {
    return unsigned(op) > unsigned(IluOp::Lit) ? "invalid ILU" : nullptr;
}

// x * y, except that a zero factor gives +0 whatever the other one is, inf and NaN included (NV_vertex_program
// 2.14.1.11; xemu _MUL tests each component). Facts §4: this holds in MUL, MAD, DP3 and DP4. Written as two selects
// of the product (no early return, no ||), so a loop over many values has no branch and MSVC vectorises it.
inline float mul0(float x, float y) {
    float product = x * y;
    product = x == 0.0f ? 0.0f : product;
    product = y == 0.0f ? 0.0f : product;
    return product;
}

// M16 vertex-op facts / NV_vertex_program 2.14.1.10.15: EXP's scalar
// operand produces three distinct coefficients, not a replicated value.
// std::exp2 is the portable mathematical reference, not silicon approximation bits.
inline std::array<float, 4> exponential_coefficients(float value) {
    const float exponential = std::exp2(value);
    if (exponential == 0.0f || std::isinf(exponential))
        return {{exponential, 0.0f, exponential, 1.0f}};
    const float integer = std::floor(value);
    return {{std::exp2(integer), value - integer, exponential, 1.0f}};
}

// NV_vertex_program 2.14.1.10.16. frexp gives an exact decomposition near
// powers of two; floor(log2(value)) could round across an exponent boundary.
// The portable CPU policy retains normalized subnormal coefficients, as
// described in the M16 vertex-op facts; GPU data admission rejects them.
inline std::array<float, 4> logarithm_coefficients(float value) {
    const float magnitude = std::fabs(value);
    if (magnitude == 0.0f) {
        const float negative_inf = -std::numeric_limits<float>::infinity();
        return {{negative_inf, 1.0f, negative_inf, 1.0f}};
    }
    if (std::isinf(magnitude)) return {{magnitude, 1.0f, magnitude, 1.0f}};
    if (std::isnan(magnitude)) return {{magnitude, magnitude, magnitude, 1.0f}};
    int exponent = 0;
    const float mantissa = std::frexp(magnitude, &exponent) * 2.0f;
    return {{float(exponent - 1), mantissa, std::log2(magnitude), 1.0f}};
}

// NV_vertex_program 2.14.1.10.17: power clamps to +/- (128 - 1/256).
// LIT uses the zero-product rule inside exp2(power * log2(base)), making
// every base to power zero equal one, even base zero/infinity/NaN.
inline std::array<float, 4> light_coefficients(float diffuse, float base, float power) {
    constexpr float kPowerLimit = 127.99609375f;
    if (diffuse < 0.0f) diffuse = 0.0f;
    if (base < 0.0f) base = 0.0f;
    if (power < -kPowerLimit) power = -kPowerLimit;
    else if (power > kPowerLimit) power = kPowerLimit;
    const float specular = diffuse > 0.0f ? std::exp2(mul0(power, std::log2(base))) : 0.0f;
    return {{1.0f, diffuse, specular, 1.0f}};
}

// MIN and MAX per component, exactly as std::min(x, y) and std::max(x, y) define them (y < x ? y : x and
// x < y ? y : x; that decides which operand a NaN comparison returns). Spelled out because MSVC does not vectorise a
// loop over std::min / std::max, which return references.
inline float minimum(float x, float y) {
    return y < x ? y : x;
}
inline float maximum(float x, float y) {
    return x < y ? y : x;
}

// RSQ: 1/sqrt(|x|), with rsq(±0) = +inf and rsq(±inf) = 0 (NV_vertex_program 2.14.1.10.7; xemu _RSQ).
// The root is assigned before the division so it is rounded to float32 first, as sqrtss would; without the assignment,
// MSVC's x86 code may divide the x87 register's wider root (see interpreter.cpp dot_product).
inline float reciprocal_square_root(float x) {
    if (x == 0.0f) return std::numeric_limits<float>::infinity();
    if (std::isinf(x)) return 0.0f;
    const float root = std::sqrt(std::fabs(x));
    return 1.0f / root;
}

// ARL: a0.x = floor(x) (NV_vertex_program 2.14.1.10.1; facts §4: float32 needs none of xemu's +0.001 bias). Clamped
// to ±1000 first, far beyond any slot a relative read can reach (0-191), so the int conversion is defined for huge
// values; NaN fails both tests and becomes -1000, an out-of-range address.
inline int address_register(float x) {
    const float f = std::floor(x);
    if (!(f >= -1000.0f)) return -1000;
    if (f > 1000.0f) return 1000;
    return int(f);
}

// t clamped away from 0 and infinity (xshader.h clamp_away_zero_inf, which calls this; facts §4 "rcc"; xemu vsh.c
// clampAwayZeroInf). Inline here so the batch interpreter's RCC loop does not call out for every vertex.
inline float clamp_away_zero_inf(float t) {
    constexpr float kSmallest = 5.42101086242752217e-20f;   // 2^-64, bit pattern 0x1F800000
    constexpr float kLargest = 18446744073709551616.0f;      // 2^64, bit pattern 0x5F800000
    if (t > 0.0f || (t == 0.0f && !std::signbit(t))) return std::min(std::max(t, kSmallest), kLargest);
    return std::min(std::max(t, -kLargest), -kSmallest);
}

// Colour outputs reach the rasterizer clamped to [0, 1], NaN as 1 (facts §4 "Output clamps"; xemu vsh.c
// clamp(NaNToOne(oD0), 0.0, 1.0)). oPos leaves raw: its w clamp belongs to the caller's conversion to clip space.
// Written with selects only (minimum, maximum), so a loop over a row of colours vectorises.
inline float colour_channel(float value) {
    const float clamped = minimum(maximum(value, 0.0f), 1.0f);
    return value != value ? 1.0f : clamped;
}

}  // namespace xshader::detail
