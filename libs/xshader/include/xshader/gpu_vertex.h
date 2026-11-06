#pragma once
// M16-D3/D8: shared decoded-program bindings for GPU source backends.
#include "xshader.h"

namespace xshader {
// How a GPU lowering writes MUL/ADD/MAD/DP3/DPH/DP4/DST arithmetic (M16 GPU
// vertex-cost note, docs/superpowers/notes/2026-10-16-m16-gpu-vertex-cost.md).
// Strict: every product and sum goes through the exceptional-value helpers
// (nv_mul's zero rule, nv_add's NaN order and opposite infinities; facts
// section 4), whatever the data. Bounded: exact only while every bound input
// and constant satisfies vertex_value_bounded. Products whose operands are
// then provably finite use native multiplication with a zero-result select,
// and sums with a provably finite operand use native addition. Values that
// may be infinite or NaN (RCP/RSQ/EXP/LOG/LIT results, intermediates whose
// bound exceeds 2^127) keep the strict helpers. The caller selects the strict
// program for every draw whose bindings fail the check.
// Native (spec M27-D2, Cg only): the bounded lowering's bound tracking and
// helper choices, with the USSE's own arithmetic where Bounded keeps NV2A
// bits: a product of finite factors is a plain multiply (no zero select, so
// a zero product may be -0), a DP3, DP4 or DPH whose products are all finite
// is dot() (the hardware's sum, not the NV2A's left-to-right one), and a
// relative read indexes the constant buffer with a0 clamped once at its ARL
// to the rows the program reads (so an a0 that sends some read of the program
// outside the buffer reads a clamped row where Bounded reads a zero one).
// Positions and colours may differ from the NV2A's in the last bits; values
// the bounds do not prove finite keep the strict helpers, as in Bounded.
enum class VertexArithmetic : uint8_t { Strict, Bounded, Native };

// Bounded bindings are finite with |x| <= 2^24. The game's 29 captured draws
// peak below 2^24 for constants (the D24 depth scale 16777215) and below 2^6
// for attributes (M16 GPU vertex-cost note, binding census).
constexpr int kBoundedBindingExponent = 24;
// float32 bits of 2^kBoundedBindingExponent. A value is bounded exactly when its bits with the sign cleared
// (bits & 0x7FFFFFFF) are at most this: larger finite magnitudes, infinity and NaN all compare above it as unsigned
// integers. Callers that scan many lanes keep the maximum of the sign-cleared bits and compare once.
constexpr uint32_t kBoundedMagnitudeBits = uint32_t(127 + kBoundedBindingExponent) << 23;
// Tests the float32 bits: NaN and infinity fail, -0 and subnormals pass.
bool vertex_value_bounded(float value);
bool vertex_values_bounded(const float* values, size_t count);

struct VertexGpuLimits {
    uint16_t declared_inputs = 0xFFFF;
    size_t attributes = 8;
    size_t constants = 96;
    bool relative_constants = false; // explicit admission of the complete 192-slot array
    // Export oPts/oB0/oB1 without widening the ordinary CPU VertexOut.
    bool auxiliary_outputs = false;
    VertexArithmetic arithmetic = VertexArithmetic::Strict;
    // Cg only: declare the constants in the M17-D6 user buffer BUFFER[0] (cg_vertex.h). False keeps them as named
    // default uniforms, which the M16 diagnostic GXM backend binds by name (libs/rhi/src/gxm/vertex_programs_vita.cpp).
    bool cg_constant_buffer = true;
};
struct VertexGpuSource {
    // Helpers plus nv2a_vertex. The backend appends its native entry and
    // exactly one target conversion; numeric bindings do not create variants.
    // Outputs: pos, d0, d1, t0..t3 (vectors), fog (scalar), then optional
    // pts/b0/b1 (vectors). Cg additionally receives inputs[] as arguments.
    std::string source;
    std::vector<uint8_t> inputs;     // compact attribute locations in this order
    std::vector<uint8_t> constants;  // guest constant slots, biased by 96
    bool relative_constants = false;
    bool auxiliary_outputs = false;
    VertexArithmetic arithmetic = VertexArithmetic::Strict;
    // The products and sums of the MAC arithmetic above, as emitted: native
    // operations (bounded programs only) and exceptional-value helper calls.
    size_t bounded_operations = 0;
    size_t strict_operations = 0;
    // Bounded lowering only: false when the bounds prove the oPos.w the program leaves is not a NaN (finite or an
    // infinity), so a window-to-clip tail can leave out its NaN test. True for a strict program (nothing is proven).
    bool position_w_may_be_nan = true;
};
} // namespace xshader
