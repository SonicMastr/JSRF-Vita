// The NV2A vertex-program interpreter (spec M3b §4.5 "Interpreter"): one vertex at a time, in float32, with the NV2A
// rules of docs/superpowers/notes/2026-10-04-m3b-facts.md §4. Programs come from decode(), which has already refused
// anything the NV2A cannot execute, so every register index here is in range. This file is compiled optimised in every
// configuration (spec M3b-R1; libs/xshader/CMakeLists.txt): it runs for every vertex of every programmable draw.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

#include "nv2a_ops.h"
#include "xshader/xshader.h"

namespace xshader {
namespace {

using detail::address_register;
using detail::colour_channel;
using detail::maximum;
using detail::minimum;
using detail::mul0;
using detail::reciprocal_square_root;
using detail::unimplemented_name;

constexpr size_t kTempCount = 13;     // r0-r11, and r12, which is oPos (xemu vsh-prog.c: "#define R12 oPos")
constexpr size_t kOPos = 12;
constexpr size_t kOutputCount = 11;   // Output::Pos .. Output::T3; oPos itself is stored as r12
constexpr int kConstantSlots = 192;   // c[-96..95]
constexpr int kConstantBias = 96;
const float kZeroVector[4] = {0.0f, 0.0f, 0.0f, 0.0f};

struct Registers {
    float r[kTempCount][4];
    float o[kOutputCount][4];   // indexed by Output; the Output::Pos row is unused because oPos is r[12]
    int a0;
};

// Facts §4 "Register file at entry": temps (0, 0, 0, 0), every output (0, 0, 0, 1), a0 = 0. r12 is oPos, so it
// starts at (0, 0, 0, 1) too.
void reset(Registers& regs) {
    std::memset(regs.r, 0, sizeof regs.r);
    for (float(&o)[4] : regs.o) {
        o[0] = o[1] = o[2] = 0.0f;
        o[3] = 1.0f;
    }
    regs.r[kOPos][3] = 1.0f;
    regs.a0 = 0;
}

float* output_register(Registers& regs, Output o) {
    return o == Output::Pos ? regs.r[kOPos] : regs.o[size_t(o)];
}

// Write masks in the NV2A bit order: x = 8, y = 4, z = 2, w = 1 (facts §3).
bool in_mask(uint8_t mask, int component) {
    return (mask & (8 >> component)) != 0;
}

void write_masked(float* dst, const float (&value)[4], uint8_t mask) {
    for (int k = 0; k < 4; ++k)
        if (in_mask(mask, k)) dst[k] = value[k];
}

void copy4(const float (&from)[4], float (&to)[4]) {
    for (int k = 0; k < 4; ++k) to[k] = from[k];
}

void replicate(float value, float (&to)[4]) {
    to[0] = to[1] = to[2] = to[3] = value;
}

void report(const char** unsupported, const char* name) {
    if (unsupported) *unsupported = name;
}

// A source after its register read, swizzle and negation. Input and constant sources read the instruction's shared
// slots. A relative constant read outside c[-96..95] reads (0, 0, 0, 0) (facts §4: NV_vertex_program's rule for its
// 0-95 range, applied to the NV2A's 192 slots).
void fetch(const Source& s, const Instruction& ins, const Registers& regs, const VertexIn& in,
           const float (&constants)[192][4], float (&out)[4]) {
    const float* reg = kZeroVector;
    switch (s.type) {
    case RegType::Temp:
        reg = regs.r[s.index];
        break;
    case RegType::Input:
        reg = in.v[ins.input_index];
        break;
    case RegType::Constant: {
        const int slot = ins.constant_index + kConstantBias + (ins.relative ? regs.a0 : 0);
        if (slot >= 0 && slot < kConstantSlots) reg = constants[slot];
        break;
    }
    }
    for (int k = 0; k < 4; ++k) out[k] = s.negate ? -reg[s.swizzle[k]] : reg[s.swizzle[k]];
}

// a.x * b.x + a.y * b.y + ..., left to right, each product and each partial sum rounded to float32 (spec §4.5: the
// interpreter runs in float32). The assignment to `sum` is what rounds: MSVC's x86 code may keep a chain of additions of
// function results (mul0 returns in the x87 register when it is not inlined, as in /Ob1 builds) in extended precision,
// and /fp:precise rounds at assignments.
float dot_product(const float (&a)[4], const float (&b)[4], int components) {
    float sum = mul0(a[0], b[0]);
    for (int k = 1; k < components; ++k) sum = sum + mul0(a[k], b[k]);
    return sum;
}

// The MAC's vector result from the sources as they were before the instruction. ARL has none (the caller writes a0).
bool run_mac(MacOp op, const float (&a)[4], const float (&b)[4], const float (&c)[4], float (&result)[4],
             const char** unsupported) {
    switch (op) {
    case MacOp::Mov:
        copy4(a, result);
        return true;
    case MacOp::Mul:
        for (int k = 0; k < 4; ++k) result[k] = mul0(a[k], b[k]);
        return true;
    case MacOp::Add:   // ADD reads A and C, not B (facts §3 "Opcode operands")
        for (int k = 0; k < 4; ++k) result[k] = a[k] + c[k];
        return true;
    case MacOp::Mad:
        for (int k = 0; k < 4; ++k) result[k] = mul0(a[k], b[k]) + c[k];
        return true;
    case MacOp::Dp3:
        replicate(dot_product(a, b, 3), result);
        return true;
    case MacOp::Dp4:
        replicate(dot_product(a, b, 4), result);
        return true;
    case MacOp::Dph:
        // NV_vertex_program1_1 2.14.1.10.18: A.w is implicitly one.
        replicate(dot_product(a, b, 3) + b[3], result);
        return true;
    case MacOp::Dst:
        // NV_vertex_program 2.14.1.10.10/.11: only Y multiplies.
        result[0] = 1; result[1] = mul0(a[1], b[1]);
        result[2] = a[2]; result[3] = b[3];
        return true;
    case MacOp::Min:
        for (int k = 0; k < 4; ++k) result[k] = minimum(a[k], b[k]);
        return true;
    case MacOp::Max:
        for (int k = 0; k < 4; ++k) result[k] = maximum(a[k], b[k]);
        return true;
    case MacOp::Slt:
        for (int k = 0; k < 4; ++k) result[k] = a[k] < b[k] ? 1.0f : 0.0f;
        return true;
    case MacOp::Sge:
        for (int k = 0; k < 4; ++k) result[k] = a[k] >= b[k] ? 1.0f : 0.0f;
        return true;
    case MacOp::Nop:
    case MacOp::Arl:
        return true;
    }
    report(unsupported, unimplemented_name(op));
    return false;
}

// The ILU's result. RCP, RCC, RSQ, EXP and LOG are scalar: they read C's x-swizzle component and replicate the
// result for RCP/RCC/RSQ; EXP/LOG produce distinct vector coefficients from
// that scalar (NV_vertex_program 2.14.1.10.15/.16). MOV and LIT read all of C.
bool run_ilu(IluOp op, const float (&c)[4], float (&result)[4], const char** unsupported) {
    switch (op) {
    case IluOp::Mov:
        copy4(c, result);
        return true;
    case IluOp::Rcc:
        replicate(clamp_away_zero_inf(1.0f / c[0]), result);
        return true;
    case IluOp::Rsq:
        replicate(reciprocal_square_root(c[0]), result);
        return true;
    case IluOp::Rcp:
        replicate(1.0f / c[0], result);
        return true;
    case IluOp::Exp: {
        const auto value = detail::exponential_coefficients(c[0]);
        std::copy(value.begin(), value.end(), result);
        return true;
    }
    case IluOp::Log: {
        const auto value = detail::logarithm_coefficients(c[0]);
        std::copy(value.begin(), value.end(), result);
        return true;
    }
    case IluOp::Lit: {
        const auto value = detail::light_coefficients(c[0], c[1], c[3]);
        std::copy(value.begin(), value.end(), result);
        return true;
    }
    case IluOp::Nop:
        return true;
    }
    report(unsupported, unimplemented_name(op));
    return false;
}

void write_output(Registers& regs, Output o, const float (&value)[4], uint8_t mask) {
    if (o == Output::Fog) {
        // Only oFog.x reaches the fog unit, and a masked write to oFog lands in x (xemu fog_mask_str; vtxFog = oFog.x).
        regs.o[size_t(Output::Fog)][0] = value[0];
        return;
    }
    write_masked(output_register(regs, o), value, mask);
}

void copy_out(const Registers& regs, VertexOut& out) {
    std::memcpy(out.pos, regs.r[kOPos], sizeof out.pos);
    for (int k = 0; k < 4; ++k) {
        out.d0[k] = colour_channel(regs.o[size_t(Output::D0)][k]);
        out.d1[k] = colour_channel(regs.o[size_t(Output::D1)][k]);
    }
    for (size_t t = 0; t < 4; ++t) std::memcpy(out.t[t], regs.o[size_t(Output::T0) + t], sizeof out.t[t]);
    out.fog = regs.o[size_t(Output::Fog)][0];
}

}  // namespace

float clamp_away_zero_inf(float t) {
    return detail::clamp_away_zero_inf(t);
}

namespace {
template<bool Points>
bool run_impl(const Program& program, const float (&constants)[192][4], const VertexIn& in, VertexOut& out,
              float* point_size, const char** unsupported) {
    Registers regs;
    reset(regs);
    const Instruction* code = program.code.data();   // a plain pointer walk: no checked-iterator cost in Debug builds
    const size_t count = program.code.size();
    for (size_t i = 0; i < count; ++i) {
        const Instruction& ins = code[i];
        const bool has_mac = ins.mac != MacOp::Nop;
        const bool has_ilu = ins.ilu != IluOp::Nop;

        // Dual issue (facts §4): both units read the registers as they were before the instruction, so every source is
        // read and both results are computed before anything is written (xemu computes the MAC into _temp_vec and
        // commits it after the ILU).
        float a[4], b[4], c[4];
        fetch(ins.a, ins, regs, in, constants, a);
        fetch(ins.b, ins, regs, in, constants, b);
        fetch(ins.c, ins, regs, in, constants, c);
        float mac[4] = {0, 0, 0, 0};
        float ilu[4] = {0, 0, 0, 0};
        if (has_mac && !run_mac(ins.mac, a, b, c, mac, unsupported)) return false;
        if (has_ilu && !run_ilu(ins.ilu, c, ilu, unsupported)) return false;

        // Temp writes (facts §3 "Destinations per instruction"): an ILU paired with a MAC writes r1, a lone ILU writes
        // r[OUT_R]; the MAC writes r[OUT_R], except that a paired MAC write to r1 is dropped (xemu: "Ignore paired MAC
        // opcodes that write to R1"). ARL writes a0.x instead.
        if (has_ilu && ins.ilu_temp_mask != 0) write_masked(regs.r[has_mac ? 1 : ins.mac_temp], ilu, ins.ilu_temp_mask);
        if (ins.mac == MacOp::Arl)
            regs.a0 = address_register(a[0]);
        else if (has_mac && ins.mac_temp_mask != 0 && !(has_ilu && ins.mac_temp == 1))
            write_masked(regs.r[ins.mac_temp], mac, ins.mac_temp_mask);
        // The output takes the result of the unit the output mux selects, independently of the temp writes.
        if (ins.output != Output::None) write_output(regs, ins.output, ins.output_from_ilu ? ilu : mac, ins.output_mask);
        if (ins.final) break;
    }
    copy_out(regs, out);
    if constexpr (Points) *point_size = regs.o[size_t(Output::Pts)][0];
    return true;
}
} // namespace

bool run(const Program& program, const float (&constants)[192][4], const VertexIn& in, VertexOut& out,
         const char** unsupported) {
    return run_impl<false>(program, constants, in, out, nullptr, unsupported);
}

bool run_with_point_size(const Program& program, const float (&constants)[192][4], const VertexIn& in,
                         VertexOut& out, float& point_size, const char** unsupported) {
    return run_impl<true>(program, constants, in, out, &point_size, unsupported);
}

}  // namespace xshader
