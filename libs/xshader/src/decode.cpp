// NV2A vertex-program decoder (spec M3b §4.5 "Decoder"). Every field position below is from the facts note §3 table,
// which is xemu's field_mapping[] (hw/xbox/nv2a/pgraph/glsl/vsh-prog.c, "DWORD BitPos BitSize") cross-checked on all
// 154 of the game's programs: dword 0 is always 0, END is set exactly on the last instruction, no used source has
// mux 0, and no output targets a constant.
#include <cstdio>
#include <string>

#include "xshader/xshader.h"

namespace xshader {
namespace {

constexpr uint32_t kProgramTypeXvs = 0x2078;   // header low 16 bits: "xvs" (xemu VSH_VERSION_XVS; facts §3)
constexpr size_t kWordsPerInstruction = 4;     // 128-bit instructions, D0..D3
constexpr int kConstantBias = 96;              // the constant field is register + 96: c[-96..95] -> 0..191
constexpr uint32_t kLastTemp = 12;             // r0-r11, plus r12, which is oPos (facts §4)
constexpr uint32_t kLastMacOp = 13;            // ARL; 14 and 15 are not opcodes (xemu mac_opcode[])

// Where a field lives: dword `word` (0-3), lowest bit `shift`, `bits` wide.
struct Field {
    uint8_t word, shift, bits;
};
constexpr Field kIluOp{1, 25, 3};
constexpr Field kMacOp{1, 21, 4};
constexpr Field kConstant{1, 13, 8};
constexpr Field kInput{1, 9, 4};
constexpr Field kATemp{2, 28, 4};
constexpr Field kBTemp{2, 13, 4};
constexpr Field kCTempHigh{2, 0, 2};   // C's temp register is split: high two bits in D2 ...
constexpr Field kCTempLow{3, 30, 2};   // ... low two bits in D3
constexpr Field kMacMask{3, 24, 4};
constexpr Field kOutTemp{3, 20, 4};    // OUT_R
constexpr Field kIluMask{3, 16, 4};
constexpr Field kOutMask{3, 12, 4};
constexpr Field kOutIsRegister{3, 11, 1};   // ORB: 1 = output register, 0 = constant (vertex state shaders only)
constexpr Field kOutAddress{3, 3, 8};
constexpr Field kOutFromIlu{3, 2, 1};  // output mux: 0 = MAC, 1 = ILU
constexpr Field kRelative{3, 1, 1};    // constant reads are c[a0.x + field - 96]
constexpr Field kFinal{3, 0, 1};       // END

// A source's negate bit sits just above its 8-bit swizzle (A: D1:8 over D1:0-7, B: D2:25 over D2:17-24, C: D2:10 over
// D2:2-9); within the swizzle, x is the top two bits and w the bottom two.
struct SourceFields {
    Field negate, swizzle, mux;
};
constexpr SourceFields kSourceA{{1, 8, 1}, {1, 0, 8}, {2, 26, 2}};
constexpr SourceFields kSourceB{{2, 25, 1}, {2, 17, 8}, {2, 11, 2}};
constexpr SourceFields kSourceC{{2, 10, 1}, {2, 2, 8}, {3, 28, 2}};

uint32_t field(const uint32_t* d, Field f) {
    return (d[f.word] >> f.shift) & ((1u << f.bits) - 1u);
}

std::string hex(uint32_t value, int digits) {
    char text[16];
    std::snprintf(text, sizeof text, "0x%0*X", digits, unsigned(value));
    return text;
}

bool fail(std::string& err, size_t instruction, const std::string& what) {
    err = "instruction " + std::to_string(instruction) + ": " + what;
    return false;
}

// Which sources each MAC op reads (facts §3 "Opcode operands", xemu mac_opcode_params[]). Every non-NOP MAC reads A;
// ADD reads A and C, not B. Every non-NOP ILU reads C.
bool mac_reads_b(MacOp op) {
    switch (op) {
    case MacOp::Mul: case MacOp::Mad: case MacOp::Dp3: case MacOp::Dph: case MacOp::Dp4: case MacOp::Dst:
    case MacOp::Min: case MacOp::Max: case MacOp::Slt: case MacOp::Sge:
        return true;
    default:
        return false;
    }
}
bool mac_reads_c(MacOp op) {
    return op == MacOp::Add || op == MacOp::Mad;
}

// The output register an address names (its low four bits; facts §3 "Output register index"). False for 1, 2 and
// 13-15, which name no register.
bool output_register(uint32_t address, Output& out) {
    switch (address & 0xF) {
    case 0: out = Output::Pos; return true;
    case 3: out = Output::D0; return true;
    case 4: out = Output::D1; return true;
    case 5: out = Output::Fog; return true;
    case 6: out = Output::Pts; return true;
    case 7: out = Output::B0; return true;
    case 8: out = Output::B1; return true;
    case 9: out = Output::T0; return true;
    case 10: out = Output::T1; return true;
    case 11: out = Output::T2; return true;
    case 12: out = Output::T3; return true;
    default: return false;
    }
}

// One source. Unused sources keep the defaults: their fields hold whatever the assembler left there.
bool decode_source(const uint32_t* d, const SourceFields& f, uint32_t temp, bool used, const char* name, size_t n,
                   const Instruction& ins, Source& s, std::string& err) {
    s = Source{};
    if (!used) return true;
    const uint32_t swizzle = field(d, f.swizzle);
    for (int k = 0; k < 4; ++k) s.swizzle[k] = uint8_t((swizzle >> (6 - 2 * k)) & 3);
    s.negate = field(d, f.negate) != 0;
    switch (field(d, f.mux)) {
    case 1:
        if (temp > kLastTemp)
            return fail(err, n, std::string("source ") + name + " reads r" + std::to_string(temp) + "; the NV2A has r0-r12");
        s.type = RegType::Temp;
        s.index = uint8_t(temp);
        return true;
    case 2:
        s.type = RegType::Input;
        s.index = ins.input_index;
        return true;
    case 3:
        s.type = RegType::Constant;
        s.index = uint8_t(ins.constant_index + kConstantBias);
        return true;
    default:
        return fail(err, n, std::string("source ") + name + " uses register mux 0, which selects no register file");
    }
}

bool decode_instruction(const uint32_t* d, size_t n, Instruction& ins, std::string& err) {
    const uint32_t mac = field(d, kMacOp);
    if (mac > kLastMacOp) return fail(err, n, "MAC opcode " + std::to_string(mac) + " is not an NV2A opcode");
    ins.mac = MacOp(mac);
    ins.ilu = IluOp(field(d, kIluOp));   // all eight 3-bit values are ILU opcodes
    ins.constant_index = int(field(d, kConstant)) - kConstantBias;
    ins.input_index = uint8_t(field(d, kInput));
    ins.relative = field(d, kRelative) != 0;
    ins.final = field(d, kFinal) != 0;

    const bool has_mac = ins.mac != MacOp::Nop;
    const bool has_ilu = ins.ilu != IluOp::Nop;
    const uint32_t c_temp = field(d, kCTempHigh) << 2 | field(d, kCTempLow);
    if (!decode_source(d, kSourceA, field(d, kATemp), has_mac, "A", n, ins, ins.a, err)) return false;
    if (!decode_source(d, kSourceB, field(d, kBTemp), mac_reads_b(ins.mac), "B", n, ins, ins.b, err)) return false;
    if (!decode_source(d, kSourceC, c_temp, mac_reads_c(ins.mac) || has_ilu, "C", n, ins, ins.c, err)) return false;

    ins.mac_temp = uint8_t(field(d, kOutTemp));
    ins.mac_temp_mask = uint8_t(field(d, kMacMask));
    ins.ilu_temp_mask = uint8_t(field(d, kIluMask));
    // The temp writes that land in r[OUT_R]: the MAC's (ARL writes a0.x instead) and a lone ILU's. A paired ILU
    // writes r1, which always exists.
    const bool writes_out_r = (has_mac && ins.mac != MacOp::Arl && ins.mac_temp_mask != 0) ||
                              (has_ilu && !has_mac && ins.ilu_temp_mask != 0);
    if (writes_out_r && ins.mac_temp > kLastTemp)
        return fail(err, n, "writes r" + std::to_string(ins.mac_temp) + "; the NV2A has r0-r12");

    ins.output_from_ilu = field(d, kOutFromIlu) != 0;
    const uint32_t out_mask = field(d, kOutMask);
    if (out_mask != 0) {
        const uint32_t address = field(d, kOutAddress);
        if (field(d, kOutIsRegister) == 0) return fail(err, n, "writes a constant register, which only vertex state shaders do");
        Output out = Output::None;
        if (!output_register(address, out))
            return fail(err, n, "writes output address " + hex(address, 2) + ", which is no output register");
        if (ins.mac == MacOp::Arl && !ins.output_from_ilu) return fail(err, n, "ARL cannot write an output register");
        // xemu decode_token emits the muxed write only for a non-NOP op, so a mux that picks an idle unit writes nothing.
        if (ins.output_from_ilu ? has_ilu : has_mac) {
            ins.output = out;
            ins.output_mask = uint8_t(out_mask);
        }
    }
    return true;
}

}  // namespace

bool decode(const uint32_t* words, size_t word_count, Program& out, std::string& err) {
    out.code.clear();
    if (word_count == 0) {
        err = "no program header";
        return false;
    }
    // The header (0x0018FF90 reads it the same way; facts §3 "Program header").
    const uint32_t type = words[0] & 0xFFFF;
    const uint32_t count = words[0] >> 16;
    if (type != kProgramTypeXvs) {
        err = "program type " + hex(type, 4) + " is not supported (only 0x2078, xvs)";
        return false;
    }
    if (count == 0) {
        err = "the header promises no instructions";
        return false;
    }
    const size_t needed = 1 + size_t(count) * kWordsPerInstruction;
    if (word_count < needed) {
        err = "the header promises " + std::to_string(count) + " instructions (" + std::to_string(needed) +
              " dwords) but the program has " + std::to_string(word_count);
        return false;
    }
    out.code.reserve(count);
    for (size_t n = 0; n < count; ++n) {
        Instruction ins;
        if (!decode_instruction(words + 1 + n * kWordsPerInstruction, n, ins, err)) {
            out.code.clear();
            return false;
        }
        out.code.push_back(ins);
        if (ins.final) return true;   // the NV2A stops at END (xemu stops decoding there too)
    }
    out.code.clear();
    err = "no instruction has the END bit";
    return false;
}

}  // namespace xshader
