// The batch interpreter (xshader/batch.h; spec M3b §4.5 "Cost", risk M3b-R1). It applies the rules run() applies
// (interpreter.cpp; facts note §4), in the same order, to a block of up to kBatchLanes vertices at a time. Per-value
// arithmetic comes from nv2a_ops.h, which run() uses too. This file is compiled optimised in every configuration
// (libs/xshader/CMakeLists.txt).
//
// Layout: a register of the block is four rows of kBatchLanes floats, one row per component (component k of the
// block's vertex i is rows[k][i]). Every op is then a plain loop over a row, which the compiler can vectorise.
#include "xshader/batch.h"

#include <algorithm>
#include <cstring>
#include <initializer_list>
#include <memory>
#include <vector>

#include "nv2a_ops.h"

namespace xshader {

namespace {

constexpr size_t kTempCount = 13;      // r0-r11, and r12, which is oPos (xemu vsh-prog.c: "#define R12 oPos")
constexpr int kOPos = 12;
constexpr size_t kOutputCount = 11;    // Output::Pos .. Output::T3; oPos itself is stored as r12
constexpr int kConstantSlots = 192;    // c[-96..95]
constexpr int kConstantBias = 96;
const float kZeroVector[4] = {0.0f, 0.0f, 0.0f, 0.0f};

// The small helpers below are marked inline: win-x86-release (RelWithDebInfo) compiles with /Ob1, which inlines only
// functions marked inline, and they run for every row of every instruction.

// Write masks in the NV2A bit order: x = 8, y = 4, z = 2, w = 1 (facts §3).
inline bool in_mask(uint8_t mask, int component) {
    return (mask & (8 >> component)) != 0;
}

}  // namespace

// One register of a block.
struct LaneRegister {
    float rows[4][kBatchLanes];
};

struct BatchWorkspace::State {
    LaneRegister r[kTempCount];      // r0-r12
    LaneRegister o[kOutputCount];    // outputs by Output; the Output::Pos entry is unused because oPos is r12
    LaneRegister v[16];              // inputs v0-v15
    int a0[kBatchLanes];
    LaneRegister source_scratch[3];  // sources a, b, c that cannot be read in place (negated, relative constant)
    std::vector<LaneRegister> broadcasts;   // each Constant source's value in every lane (PreparedSource::broadcast)
    LaneRegister mac_result, ilu_result;
    LaneRegister zero;               // (0, 0, 0, 0): the result of an idle unit (run() leaves its result at zero)
};

BatchWorkspace::BatchWorkspace() : state_(std::make_unique<State>()) {}   // value-initialised: all zero
BatchWorkspace::~BatchWorkspace() = default;

namespace {

using State = BatchWorkspace::State;
using detail::address_register;
using detail::colour_channel;
using detail::mul0;
using detail::reciprocal_square_root;

// ---- Preparation ----

PreparedSource prepare_source(const Source& s, const Instruction& ins) {
    PreparedSource p;
    std::copy(s.swizzle, s.swizzle + 4, p.swizzle);
    p.negate = s.negate;
    switch (s.type) {
    case RegType::Temp:
        p.file = SourceFile::Temp;
        p.index = s.index;
        break;
    case RegType::Input:   // the instruction's one input slot (facts §3), as run() reads it
        p.file = SourceFile::Input;
        p.index = ins.input_index;
        break;
    case RegType::Constant:   // the instruction's one constant slot, a0-relative or not
        p.file = ins.relative ? SourceFile::RelativeConstant : SourceFile::Constant;
        p.index = int16_t(ins.constant_index + kConstantBias);
        break;
    }
    return p;
}

// The name run() reports for this instruction, or null: run() tries the MAC before the ILU.
const char* unimplemented_op(const Instruction& ins) {
    if (ins.mac != MacOp::Nop && detail::unimplemented_name(ins.mac)) return detail::unimplemented_name(ins.mac);
    if (ins.ilu != IluOp::Nop) return detail::unimplemented_name(ins.ilu);
    return nullptr;
}

PreparedInstruction prepare_instruction(const Instruction& ins) {
    PreparedInstruction p;
    p.mac = ins.mac;
    p.ilu = ins.ilu;
    const bool has_mac = ins.mac != MacOp::Nop;
    const bool has_ilu = ins.ilu != IluOp::Nop;
    p.reads_a = has_mac;
    p.reads_b = detail::mac_reads_b(ins.mac);
    p.reads_c = detail::mac_reads_c(ins.mac) || has_ilu;
    p.a = prepare_source(ins.a, ins);
    p.b = prepare_source(ins.b, ins);
    p.c = prepare_source(ins.c, ins);
    // Destinations (facts §3 "Destinations per instruction"): a paired ILU writes r1, a lone ILU r[OUT_R]; the MAC
    // writes r[OUT_R], except that a paired MAC write to r1 is dropped; ARL writes a0.x instead.
    if (has_ilu && ins.ilu_temp_mask != 0) {
        p.ilu_temp = int8_t(has_mac ? 1 : ins.mac_temp);
        p.ilu_mask = ins.ilu_temp_mask;
    }
    p.writes_a0 = ins.mac == MacOp::Arl;
    if (has_mac && !p.writes_a0 && ins.mac_temp_mask != 0 && !(has_ilu && ins.mac_temp == 1)) {
        p.mac_temp = int8_t(ins.mac_temp);
        p.mac_mask = ins.mac_temp_mask;
    }
    p.output = ins.output;
    p.output_mask = ins.output_mask;
    p.output_from_ilu = ins.output_from_ilu;
    return p;
}

// Every source the instruction reads, in a, b, c order.
template <typename Visit>
void for_each_source(PreparedInstruction& ins, Visit visit) {
    if (ins.reads_a) visit(ins.a);
    if (ins.reads_b) visit(ins.b);
    if (ins.reads_c) visit(ins.c);
}

// The NV2A mask bit of component k (x = 8, y = 4, z = 2, w = 1).
inline uint8_t component_bit(int k) {
    return uint8_t(8 >> k);
}

// What prepare() learns about a program's register use while it walks the instructions in order.
struct RegisterUse {
    uint8_t temp_written[kTempCount] = {};     // components written so far
    uint8_t output_written[kOutputCount] = {};
};

// A source read: temp components not written yet must hold their start value (a swizzle entry counts as a read
// whether or not the op uses that component, which can only reset more than needed).
void note_read(const PreparedSource& s, const RegisterUse& use, PreparedProgram& program) {
    if (s.file == SourceFile::Input) program.inputs_read |= uint16_t(1u << s.index);
    if (s.file == SourceFile::RelativeConstant) program.uses_a0 = true;
    if (s.file != SourceFile::Temp) return;
    for (int k = 0; k < 4; ++k) {
        const uint8_t bit = component_bit(s.swizzle[k]);
        if ((use.temp_written[s.index] & bit) == 0) program.temp_start[s.index] |= bit;
    }
}

// The instruction's writes, after its reads (dual issue). The output mux's write to oPos lands in r12; a write to
// oFog lands in x whatever its mask (as in run()).
void note_writes(const PreparedInstruction& ins, RegisterUse& use, PreparedProgram& program) {
    if (ins.ilu_temp >= 0) use.temp_written[ins.ilu_temp] |= ins.ilu_mask;
    if (ins.mac_temp >= 0) use.temp_written[ins.mac_temp] |= ins.mac_mask;
    if (ins.writes_a0) program.uses_a0 = true;
    if (ins.output == Output::None) return;
    program.outputs_written |= uint16_t(1u << size_t(ins.output));
    if (ins.output == Output::Pos) use.temp_written[kOPos] |= ins.output_mask;
    else use.output_written[size_t(ins.output)] |= ins.output == Output::Fog ? component_bit(0) : ins.output_mask;
}

// ---- One block ----

// The four rows that hold a source's or a result's components, after swizzle and negation.
struct Rows {
    const float* c[4];
};

inline Rows rows_of(const LaneRegister& reg) {
    return Rows{{reg.rows[0], reg.rows[1], reg.rows[2], reg.rows[3]}};
}

inline Rows replicated(const float* row) {
    return Rows{{row, row, row, row}};
}

inline void fill_row(float* row, float value, size_t n) {
    for (size_t i = 0; i < n; ++i) row[i] = value;
}

inline void copy_row(float* to, const float* from, size_t n) {
    std::memcpy(to, from, n * sizeof(float));
}

// The broadcast registers of the program's Constant sources: the constant (or (0, 0, 0, 0) outside c[-96..95], as
// run() reads it), swizzled and negated, in the first n lanes. Done once per run_batch call.
void fill_broadcasts(const PreparedProgram& program, const float (&constants)[192][4], size_t n, State& st) {
    if (st.broadcasts.size() < program.broadcast_count) st.broadcasts.resize(program.broadcast_count);
    for (const PreparedInstruction& ins : program.code) {
        for (const PreparedSource* s : {&ins.a, &ins.b, &ins.c}) {
            if (s->broadcast < 0) continue;
            const float* value = s->index >= 0 && s->index < kConstantSlots ? constants[s->index] : kZeroVector;
            LaneRegister& reg = st.broadcasts[size_t(s->broadcast)];
            for (int k = 0; k < 4; ++k) {
                const float component = value[s->swizzle[k]];
                fill_row(reg.rows[k], s->negate ? -component : component, n);
            }
        }
    }
}

// Inputs the program reads, from the callers' per-vertex layout into rows.
void load_inputs(const PreparedProgram& program, const VertexIn* in, size_t n, State& st) {
    for (int reg = 0; reg < 16; ++reg) {
        if ((program.inputs_read & (1u << reg)) == 0) continue;
        LaneRegister& v = st.v[reg];
        for (size_t i = 0; i < n; ++i)
            for (int k = 0; k < 4; ++k) v.rows[k][i] = in[i].v[reg][k];
    }
}

// A register's start value (facts §4 "Register file at entry"): temps (0, 0, 0, 0); outputs, and r12 since it is
// oPos, (0, 0, 0, 1).
inline float start_value(int component, bool is_output_or_opos) {
    return is_output_or_opos && component == 3 ? 1.0f : 0.0f;
}

// Once per call: the components of written outputs that the program never writes (PreparedProgram::output_start).
// No instruction touches them, so they keep the value through every block.
void set_output_start(const PreparedProgram& program, size_t n, State& st) {
    for (size_t o = 0; o < kOutputCount; ++o)
        for (int k = 0; k < 4; ++k)
            if (in_mask(program.output_start[o], k)) fill_row(st.o[o].rows[k], start_value(k, true), n);
}

// Every block: the temp components the block can observe before writing them (PreparedProgram::temp_start), and a0
// (0) when the program uses it.
void reset_temps(const PreparedProgram& program, size_t n, State& st) {
    for (int t = 0; t < int(kTempCount); ++t)
        for (int k = 0; k < 4; ++k)
            if (in_mask(program.temp_start[t], k)) fill_row(st.r[t].rows[k], start_value(k, t == kOPos), n);
    if (program.uses_a0) std::fill(st.a0, st.a0 + n, 0);
}

// A source's rows. Temps and inputs without negation are read in place, constants from their broadcast register;
// negated temps and inputs and relative constants are written into `scratch` first. A relative read outside
// c[-96..95] reads (0, 0, 0, 0) (facts §4, the NV_vertex_program rule), as in run().
Rows read_source(const PreparedSource& s, const float (&constants)[192][4], size_t n, const State& st,
                 LaneRegister& scratch) {
    switch (s.file) {
    case SourceFile::Temp:
    case SourceFile::Input: {
        const LaneRegister& reg = s.file == SourceFile::Temp ? st.r[s.index] : st.v[s.index];
        Rows rows;
        for (int k = 0; k < 4; ++k) rows.c[k] = reg.rows[s.swizzle[k]];
        if (!s.negate) return rows;
        for (int k = 0; k < 4; ++k)
            for (size_t i = 0; i < n; ++i) scratch.rows[k][i] = -rows.c[k][i];
        return rows_of(scratch);
    }
    case SourceFile::Constant:   // filled once per call by fill_broadcasts
        return rows_of(st.broadcasts[size_t(s.broadcast)]);
    case SourceFile::RelativeConstant:
        for (size_t i = 0; i < n; ++i) {
            const int slot = s.index + st.a0[i];
            const float* value = slot >= 0 && slot < kConstantSlots ? constants[slot] : kZeroVector;
            for (int k = 0; k < 4; ++k) {
                const float component = value[s.swizzle[k]];
                scratch.rows[k][i] = s.negate ? -component : component;
            }
        }
        return rows_of(scratch);
    }
    return rows_of(st.zero);
}

// sum = a.x * b.x + a.y * b.y (+ a.z * b.z (+ a.w * b.w)) with mul0's zero rule, added left to right as run() adds
// them. One simple loop per term (rather than one loop with all of them), which MSVC vectorises.
void dot_product(const Rows& a, const Rows& b, int components, size_t n, float* __restrict sum) {
    {
        const float* __restrict x = a.c[0];
        const float* __restrict y = b.c[0];
        for (size_t i = 0; i < n; ++i) sum[i] = mul0(x[i], y[i]);
    }
    for (int k = 1; k < components; ++k) {
        const float* __restrict x = a.c[k];
        const float* __restrict y = b.c[k];
        for (size_t i = 0; i < n; ++i) sum[i] = sum[i] + mul0(x[i], y[i]);
    }
}

// The MAC's result rows, computed into `result` (never a register, so the writes that follow cannot change it while
// it is being copied). The row loops use __restrict pointers (accepted by MSVC, GCC and Clang): result rows and source
// rows never overlap, and saying so lets the compiler vectorise. ARL's result is a0, written by the caller; it and an
// idle MAC give (0, 0, 0, 0), as in run().
Rows compute_mac(MacOp op, const Rows& a, const Rows& b, const Rows& c, size_t n, State& st) {
    LaneRegister& result = st.mac_result;
    switch (op) {
    case MacOp::Mov:
        for (int k = 0; k < 4; ++k) copy_row(result.rows[k], a.c[k], n);
        return rows_of(result);
    case MacOp::Mul:
        for (int k = 0; k < 4; ++k) {
            float* __restrict out = result.rows[k];
            const float* __restrict x = a.c[k];
            const float* __restrict y = b.c[k];
            for (size_t i = 0; i < n; ++i) out[i] = mul0(x[i], y[i]);
        }
        return rows_of(result);
    case MacOp::Add:   // ADD reads A and C, not B (facts §3 "Opcode operands")
        for (int k = 0; k < 4; ++k) {
            float* __restrict out = result.rows[k];
            const float* __restrict x = a.c[k];
            const float* __restrict z = c.c[k];
            for (size_t i = 0; i < n; ++i) out[i] = x[i] + z[i];
        }
        return rows_of(result);
    case MacOp::Mad:
        for (int k = 0; k < 4; ++k) {
            float* __restrict out = result.rows[k];
            const float* __restrict x = a.c[k];
            const float* __restrict y = b.c[k];
            const float* __restrict z = c.c[k];
            for (size_t i = 0; i < n; ++i) out[i] = mul0(x[i], y[i]) + z[i];
        }
        return rows_of(result);
    case MacOp::Dp3:   // one scalar per vertex, replicated: every component row is the same row
        dot_product(a, b, 3, n, result.rows[0]);
        return replicated(result.rows[0]);
    case MacOp::Dp4:
        dot_product(a, b, 4, n, result.rows[0]);
        return replicated(result.rows[0]);
    case MacOp::Dph:
        dot_product(a, b, 3, n, result.rows[0]);
        for (size_t i = 0; i < n; ++i) result.rows[0][i] = result.rows[0][i] + b.c[3][i];
        return replicated(result.rows[0]);
    case MacOp::Dst:
        fill_row(result.rows[0], 1.0f, n);
        for (size_t i = 0; i < n; ++i) result.rows[1][i] = mul0(a.c[1][i], b.c[1][i]);
        copy_row(result.rows[2], a.c[2], n);
        copy_row(result.rows[3], b.c[3], n);
        return rows_of(result);
    case MacOp::Min:
        for (int k = 0; k < 4; ++k) {
            float* __restrict out = result.rows[k];
            const float* __restrict x = a.c[k];
            const float* __restrict y = b.c[k];
            for (size_t i = 0; i < n; ++i) out[i] = detail::minimum(x[i], y[i]);
        }
        return rows_of(result);
    case MacOp::Max:
        for (int k = 0; k < 4; ++k) {
            float* __restrict out = result.rows[k];
            const float* __restrict x = a.c[k];
            const float* __restrict y = b.c[k];
            for (size_t i = 0; i < n; ++i) out[i] = detail::maximum(x[i], y[i]);
        }
        return rows_of(result);
    case MacOp::Slt:
        for (int k = 0; k < 4; ++k) {
            float* __restrict out = result.rows[k];
            const float* __restrict x = a.c[k];
            const float* __restrict y = b.c[k];
            for (size_t i = 0; i < n; ++i) out[i] = x[i] < y[i] ? 1.0f : 0.0f;
        }
        return rows_of(result);
    case MacOp::Sge:
        for (int k = 0; k < 4; ++k) {
            float* __restrict out = result.rows[k];
            const float* __restrict x = a.c[k];
            const float* __restrict y = b.c[k];
            for (size_t i = 0; i < n; ++i) out[i] = x[i] >= y[i] ? 1.0f : 0.0f;
        }
        return rows_of(result);
    case MacOp::Nop:
    case MacOp::Arl:
        break;
    }
    return rows_of(st.zero);
}

// The ILU's result rows. RCC and RSQ are scalar: they read C's x-swizzle row and replicate the result (facts §3, xemu
// ilu_force_scalar); MOV copies all of C.
Rows compute_ilu(IluOp op, const Rows& c, size_t n, State& st) {
    LaneRegister& result = st.ilu_result;
    switch (op) {
    case IluOp::Mov:
        for (int k = 0; k < 4; ++k) copy_row(result.rows[k], c.c[k], n);
        return rows_of(result);
    case IluOp::Rcc: {
        float* __restrict out = result.rows[0];
        const float* __restrict x = c.c[0];
        for (size_t i = 0; i < n; ++i) out[i] = detail::clamp_away_zero_inf(1.0f / x[i]);
        return replicated(result.rows[0]);
    }
    case IluOp::Rcp:
        for (size_t i = 0; i < n; ++i) result.rows[0][i] = 1.0f / c.c[0][i];
        return replicated(result.rows[0]);
    case IluOp::Rsq: {
        float* __restrict out = result.rows[0];
        const float* __restrict x = c.c[0];
        for (size_t i = 0; i < n; ++i) out[i] = reciprocal_square_root(x[i]);
        return replicated(result.rows[0]);
    }
    case IluOp::Exp:
    case IluOp::Log:
    case IluOp::Lit:
        for (size_t i = 0; i < n; ++i) {
            const auto value = op == IluOp::Exp ? detail::exponential_coefficients(c.c[0][i]) :
                op == IluOp::Log ? detail::logarithm_coefficients(c.c[0][i]) :
                detail::light_coefficients(c.c[0][i], c.c[1][i], c.c[3][i]);
            for (unsigned k = 0; k < 4; ++k) result.rows[k][i] = value[k];
        }
        return rows_of(result);
    case IluOp::Nop:
        break;
    }
    return rows_of(st.zero);
}

void write_masked(const Rows& value, uint8_t mask, size_t n, LaneRegister& to) {
    for (int k = 0; k < 4; ++k)
        if (in_mask(mask, k)) copy_row(to.rows[k], value.c[k], n);
}

void execute(const PreparedInstruction& ins, const float (&constants)[192][4], size_t n, State& st) {
    // Dual issue (facts §4): both units read the registers as they were before the instruction, so every source is
    // read and both results are computed before anything is written.
    const Rows none = rows_of(st.zero);
    const Rows a = ins.reads_a ? read_source(ins.a, constants, n, st, st.source_scratch[0]) : none;
    const Rows b = ins.reads_b ? read_source(ins.b, constants, n, st, st.source_scratch[1]) : none;
    const Rows c = ins.reads_c ? read_source(ins.c, constants, n, st, st.source_scratch[2]) : none;
    const Rows mac = compute_mac(ins.mac, a, b, c, n, st);
    const Rows ilu = compute_ilu(ins.ilu, c, n, st);

    // ARL's a0 goes first: `a` may point at a register the writes below change, and nothing reads a0 any more in this
    // instruction (relative sources were gathered above).
    if (ins.writes_a0)
        for (size_t i = 0; i < n; ++i) st.a0[i] = address_register(a.c[0][i]);
    // Temp writes, then the output, in run()'s order (the output may be oPos = r12, which a temp write may also hit).
    if (ins.ilu_temp >= 0) write_masked(ilu, ins.ilu_mask, n, st.r[ins.ilu_temp]);
    if (ins.mac_temp >= 0) write_masked(mac, ins.mac_mask, n, st.r[ins.mac_temp]);
    if (ins.output == Output::None) return;
    const Rows& value = ins.output_from_ilu ? ilu : mac;
    if (ins.output == Output::Fog) {
        // Only oFog.x reaches the fog unit, and a masked write to oFog lands in x (xemu fog_mask_str), as in run().
        copy_row(st.o[size_t(Output::Fog)].rows[0], value.c[0], n);
        return;
    }
    write_masked(value, ins.output_mask, n, ins.output == Output::Pos ? st.r[kOPos] : st.o[size_t(ins.output)]);
}

// oD0 and oD1 reach the rasterizer clamped to [0, 1], NaN as 1 (colour_channel; facts §4 "Output clamps"). Done on
// the rows, where the loop vectorises, before they are copied out. The rows are not read again in this block, and the
// start components set once per call are already in range, so clamping in place changes nothing else.
void clamp_colours(const PreparedProgram& program, size_t n, State& st) {
    for (const Output o : {Output::D0, Output::D1}) {
        if ((program.outputs_written & (1u << size_t(o))) == 0) continue;
        for (float* row : st.o[size_t(o)].rows)
            for (size_t i = 0; i < n; ++i) row[i] = colour_channel(row[i]);
    }
}

// One vector output of the block into each vertex's field(vertex) (d0, d1, t[n]): the rows of `reg`, or the start
// value (0, 0, 0, 1) when the program never writes the output (reg null; oD0/oD1 clamped leave it unchanged).
template <typename Field>
void store_vector(const LaneRegister* reg, size_t n, VertexOut* out, Field field) {
    if (!reg) {
        for (size_t i = 0; i < n; ++i) {
            float* to = field(out[i]);
            to[0] = to[1] = to[2] = 0.0f;
            to[3] = 1.0f;
        }
        return;
    }
    for (size_t i = 0; i < n; ++i) {
        float* to = field(out[i]);
        to[0] = reg->rows[0][i];
        to[1] = reg->rows[1][i];
        to[2] = reg->rows[2][i];
        to[3] = reg->rows[3][i];
    }
}

// The block's results in the callers' per-vertex layout, as run()'s copy_out gives them: oPos raw, oD0/oD1 clamped,
// oT0-oT3 raw, oFog.x. Outputs the program never writes keep their start value (0, 0, 0, 1) (oFog.x: 0).
void store_outputs(const PreparedProgram& program, size_t n, State& st, VertexOut* out) {
    clamp_colours(program, n, st);
    // The register an output's values come from, or null when the program never writes it.
    const auto source = [&](Output o) {
        return (program.outputs_written & (1u << size_t(o))) != 0 ? &st.o[size_t(o)] : nullptr;
    };
    store_vector(&st.r[kOPos], n, out, [](VertexOut& v) { return v.pos; });
    store_vector(source(Output::D0), n, out, [](VertexOut& v) { return v.d0; });
    store_vector(source(Output::D1), n, out, [](VertexOut& v) { return v.d1; });
    for (size_t t = 0; t < 4; ++t)
        store_vector(source(Output(size_t(Output::T0) + t)), n, out, [t](VertexOut& v) { return v.t[t]; });
    const LaneRegister* fog = source(Output::Fog);
    for (size_t i = 0; i < n; ++i) out[i].fog = fog ? fog->rows[0][i] : 0.0f;
}

}  // namespace

PreparedProgram prepare(const Program& program) {
    PreparedProgram p;
    RegisterUse use;
    for (const Instruction& ins : program.code) {
        if (!p.unsupported) p.unsupported = unimplemented_op(ins);
        PreparedInstruction prepared = prepare_instruction(ins);
        for_each_source(prepared, [&](PreparedSource& s) {
            note_read(s, use, p);
            if (s.file == SourceFile::Constant) s.broadcast = int16_t(p.broadcast_count++);
        });
        note_writes(prepared, use, p);
        p.code.push_back(prepared);
        if (ins.final) break;   // the NV2A stops at END, and so does run()
    }
    // r12 is copied out as oPos, so the components nothing writes keep their start value to the end; outputs too.
    p.temp_start[kOPos] |= uint8_t(~use.temp_written[kOPos] & 0xF);
    for (size_t o = 0; o < kOutputCount; ++o)
        if (Output(o) != Output::Pos && (p.outputs_written & (1u << o)))
            p.output_start[o] = uint8_t(~use.output_written[o] & 0xF);
    return p;
}

namespace {
template<bool Points>
bool run_batch_impl(const PreparedProgram& program, const float (&constants)[192][4], const VertexIn* in, size_t count,
                    VertexOut* out, float* point_sizes, BatchWorkspace& workspace, const char** unsupported) {
    if (program.unsupported) {
        if (unsupported) *unsupported = program.unsupported;
        return false;
    }
    State& st = workspace.state();
    fill_broadcasts(program, constants, std::min(count, kBatchLanes), st);
    set_output_start(program, std::min(count, kBatchLanes), st);
    for (size_t first = 0; first < count; first += kBatchLanes) {
        const size_t n = std::min(kBatchLanes, count - first);
        load_inputs(program, in + first, n, st);
        reset_temps(program, n, st);
        for (const PreparedInstruction& ins : program.code) execute(ins, constants, n, st);
        store_outputs(program, n, st, out + first);
        if constexpr (Points) {
            // Never-written outputs have no initialized workspace rows.
            // Written outputs already have their untouched components reset
            // by set_output_start, including a masked-out oPts.x.
            const bool written = (program.outputs_written & (1u << size_t(Output::Pts))) != 0;
            for (size_t i = 0; i < n; ++i)
                point_sizes[first + i] = written ? st.o[size_t(Output::Pts)].rows[0][i] : 0.0f;
        }
    }
    return true;
}
} // namespace

bool run_batch(const PreparedProgram& program, const float (&constants)[192][4], const VertexIn* in, size_t count,
               VertexOut* out, BatchWorkspace& workspace, const char** unsupported) {
    return run_batch_impl<false>(program, constants, in, count, out, nullptr, workspace, unsupported);
}

bool run_batch_with_point_sizes(const PreparedProgram& program, const float (&constants)[192][4],
                               const VertexIn* in, size_t count, VertexOut* out, float* point_sizes,
                               BatchWorkspace& workspace, const char** unsupported) {
    return run_batch_impl<true>(program, constants, in, count, out, point_sizes, workspace, unsupported);
}

}  // namespace xshader
