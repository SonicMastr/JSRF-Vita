#pragma once
// xshader: NV2A vertex programs (spec M3b §4.5; umbrella spec §9.3). decode() turns the XDK's microcode into
// Instructions once, at CreateVertexShader; run() interprets one vertex at a time on the CPU and is the reference for
// the fast path in xshader/batch.h, which draws use. Portable C++17, no dependencies.
//
// Bit layout and semantics: docs/superpowers/notes/2026-10-04-m3b-facts.md §3 (xemu vsh-prog.c field_mapping[],
// checked on all 154 of the game's programs) and §4.
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace xshader {

// MAC (vector unit) opcodes, numbered as their 4-bit field D1:21-24 (facts §3).
enum class MacOp : uint8_t { Nop, Mov, Mul, Add, Mad, Dp3, Dph, Dp4, Dst, Min, Max, Slt, Sge, Arl };
// ILU (scalar/special-function unit) opcodes, numbered as their 3-bit field D1:25-27 (facts §3).
enum class IluOp : uint8_t { Nop, Mov, Rcp, Rcc, Rsq, Exp, Log, Lit };
// A source's register file, from its 2-bit mux field: 1 temp (r), 2 input (v), 3 constant (c). 0 is invalid.
enum class RegType : uint8_t { Temp, Input, Constant };

// One source operand.
//   index: r0-r12 for Temp (r12 is oPos); the instruction's input_index for Input; the instruction's raw constant
//          field (constant_index + 96, 0-191) for Constant. The interpreter reads Input and Constant through the
//          instruction's shared slots, as the NV2A does.
//   swizzle[k]: the component (0 x, 1 y, 2 z, 3 w) that feeds component k.
struct Source {
    RegType type = RegType::Temp;
    uint8_t index = 0;
    uint8_t swizzle[4] = {0, 1, 2, 3};
    bool negate = false;
};

// Output registers. The NV2A output address (its low 4 bits) is 0 oPos, 3 oD0, 4 oD1, 5 oFog, 6 oPts, 7 oB0, 8 oB1,
// 9-12 oT0-oT3 (facts §3, xemu out_reg_name).
enum class Output : uint8_t { Pos, D0, D1, Fog, Pts, B0, B1, T0, T1, T2, T3, None };

// One decoded 128-bit instruction. Write masks use the NV2A bit order: x = 8, y = 4, z = 2, w = 1.
struct Instruction {
    MacOp mac = MacOp::Nop;
    IluOp ilu = IluOp::Nop;
    Source a, b, c;                  // MAC uses a, b, c as its op needs; ILU uses c
    int constant_index = 0;          // -96..95 (the instruction's one constant slot)
    bool relative = false;           // constant read is c[a0.x + constant_index]
    uint8_t input_index = 0;         // the instruction's one input slot
    // mac_temp is the OUT_R field (D3:20-23). The decoder keeps the raw fields; the interpreter applies the NV2A
    // destination rules (facts §3 "Destinations per instruction"): the MAC writes r[mac_temp] with mac_temp_mask; an
    // ILU without a MAC also writes r[mac_temp]; an ILU paired with a MAC writes r1 instead; a paired MAC write to r1
    // is dropped; ARL writes a0.x.
    uint8_t mac_temp = 0, mac_temp_mask = 0;
    uint8_t ilu_temp_mask = 0;
    // output is None (and output_mask 0) when the output mask is 0 or the unit the output mux selects is NOP.
    Output output = Output::None;
    bool output_from_ilu = false;
    uint8_t output_mask = 0;
    bool final = false;
};

struct Program {
    std::vector<Instruction> code;   // up to and including the first END instruction
};

// microcode: the record's words including the header dword (type 0x2078 in the low 16 bits, the instruction count in
// the high 16), then 4 dwords per instruction. False, with err set and `out` empty, on a malformed program: another
// header type, a length short of what the header promises, no END, or an instruction the NV2A cannot execute (MAC
// opcode 14 or 15, a used source with mux 0, r13-r15, a constant or invalid output register, ARL writing an output).
bool decode(const uint32_t* words, size_t word_count, Program& out, std::string& err);

// One vertex's inputs v0-v15, already expanded to four floats from the vertex declaration (xd3d8 does that: FLOAT1-3
// padded with (0, 0, 1), PBYTE4 bytes / 255; facts §4).
struct VertexIn {
    float v[16][4] = {};
};

// One vertex's outputs. pos is oPos as the program left it: after the XDK fix-up, (x, y, z) are NV2A window
// coordinates and w the clip-space w (facts §2). d0 and d1 are clamped to [0, 1] with NaN as 1; t are oT0-oT3 and fog
// is oFog.x, unclamped. Outputs a program never writes come back as the NV2A's (0, 0, 0, 1).
struct VertexOut {
    float pos[4] = {0, 0, 0, 1};
    float d0[4] = {0, 0, 0, 1};
    float d1[4] = {0, 0, 0, 0};
    float t[4][4] = {};
    float fog = 0;
};

// Runs `program` (from decode()) for one vertex in float32 under the NV2A rules of the facts note §4. constants: c[-96..95]
// at index register + 96. Every decoded MAC/ILU opcode is implemented. For an invalid manually constructed opcode,
// returns false with *unsupported = "invalid MAC" or "invalid ILU"; `out` is then unspecified.
// `unsupported` may be null. EXP/LOG/LIT approximations follow the M16 vertex-op facts.
bool run(const Program& program, const float (&constants)[192][4], const VertexIn& in, VertexOut& out,
         const char** unsupported);

// M16 point parity: execute once and additionally export raw oPts.x. Its
// entry value is zero (facts section 4); masks and output-unit selection
// follow the same rules as every other output. VertexOut's ABI is unchanged.
bool run_with_point_size(const Program& program, const float (&constants)[192][4], const VertexIn& in,
                         VertexOut& out, float& point_size, const char** unsupported);

// t clamped away from 0 and infinity: to [2^-64, 2^64] when t > 0 or t is +0, otherwise to [-2^64, -2^-64]; NaN stays
// NaN (facts §4; xemu vsh.c clampAwayZeroInf). rcc uses it, and so does xd3d8 for oPos.w, as xemu's tail does.
float clamp_away_zero_inf(float t);

}  // namespace xshader
