// The NV2A vertex-program decoder (spec M3b §4.5, §5.1; facts note §3: the field table from xemu vsh-prog.c, checked
// on all 154 of the game's programs).
#include <doctest/doctest.h>
#include <xshader/xshader.h>

#include <array>
#include <string>
#include <utility>
#include <vector>

#include "microcode_builder.h"

using namespace xshader;
using namespace xshader_test;

namespace {

void check_source(const Source& s, RegType type, int index, std::array<int, 4> swizzle, bool negate) {
    CHECK(s.type == type);
    CHECK(int(s.index) == index);
    for (int k = 0; k < 4; ++k) CHECK(int(s.swizzle[k]) == swizzle[k]);
    CHECK(s.negate == negate);
}

// Decodes a one-instruction program; END is set here so each test sets only the fields it checks.
Instruction decode_one(Fields f) {
    f.final = 1;
    const std::vector<uint32_t> words = program({encode(f)});
    Program p;
    std::string err;
    REQUIRE_MESSAGE(decode(words.data(), words.size(), p, err), err);
    REQUIRE(p.code.size() == 1);
    return p.code[0];
}

// The error for a program decode() must refuse; the output program is left empty.
std::string decode_error(const std::vector<uint32_t>& words) {
    Program p;
    p.code.resize(3);   // stale contents a failed decode must clear
    std::string err;
    CHECK_FALSE(decode(words.data(), words.size(), p, err));
    CHECK(p.code.empty());
    return err;
}

}  // namespace

TEST_CASE("the test microcode builder reproduces the XDK fix-up words") {
    // mul oPos.xyz, r12, c[-38] + rcc r1.x, r12.w: ILU 3 (RCC), MAC 2 (MUL), constant field 58 (-38 + 96), A = r12,
    // B = constant, C = r12.wwww, OUT_R 7 (unused), ILU mask x, output mask xyz to address 0 (oPos).
    Fields mul;
    mul.ilu = kIluRcc;
    mul.mac = kMacMul;
    mul.constant = 58;
    mul.a_temp = 12;
    mul.b_mux = kMuxConstant;
    mul.c_swizzle = kWWWW;
    mul.c_temp = 12;
    mul.out_temp = 7;
    mul.ilu_mask = 8;
    mul.out_mask = 0xE;
    mul.out_address = 0;
    CHECK(encode(mul) == kFixupMul);
    // mad oPos.xyz, r12, r1.x, c[-37] (END): MAC 4 (MAD), constant field 59, A = r12, B = r1.xxxx, C = constant.
    Fields mad;
    mad.mac = kMacMad;
    mad.constant = 59;
    mad.a_temp = 12;
    mad.b_swizzle = kXXXX;
    mad.b_temp = 1;
    mad.c_mux = kMuxConstant;
    mad.out_temp = 7;
    mad.out_mask = 0xE;
    mad.out_address = 0;
    mad.final = 1;
    CHECK(encode(mad) == kFixupMad);
}

TEST_CASE("decode reads every field of the XDK fix-up") {
    const std::vector<uint32_t> words = program({kFixupMul, kFixupMad});
    CHECK(words[0] == 0x00022078);
    Program p;
    std::string err;
    REQUIRE_MESSAGE(decode(words.data(), words.size(), p, err), err);
    REQUIRE(p.code.size() == 2);

    // Facts §3 "Swizzle check against real words", second example.
    const Instruction& mul = p.code[0];
    CHECK(mul.mac == MacOp::Mul);                                   // (0x0647401B >> 21) & 0xF = 2
    CHECK(mul.ilu == IluOp::Rcc);                                   // (0x0647401B >> 25) & 7 = 3
    check_source(mul.a, RegType::Temp, 12, {0, 1, 2, 3}, false);    // r12 (0xC4361BFF >> 28), mux 1, swizzle 0x1B
    check_source(mul.b, RegType::Constant, 58, {0, 1, 2, 3}, false);   // c[-38]: index = the raw field 58
    check_source(mul.c, RegType::Temp, 12, {3, 3, 3, 3}, false);    // rC = (0xFF & 3) << 2 | 0x1078E800 >> 30 = 12; .wwww
    CHECK(mul.constant_index == -38);
    CHECK_FALSE(mul.relative);
    CHECK(mul.input_index == 0);
    CHECK(mul.mac_temp == 7);
    CHECK(mul.mac_temp_mask == 0);
    CHECK(mul.ilu_temp_mask == 8);                                  // x: r1.x, because the ILU is paired
    CHECK(mul.output == Output::Pos);
    CHECK_FALSE(mul.output_from_ilu);                               // the MAC's product goes to oPos
    CHECK(mul.output_mask == 0xE);                                  // xyz
    CHECK_FALSE(mul.final);

    const Instruction& mad = p.code[1];
    CHECK(mad.mac == MacOp::Mad);                                   // (0x0087601B >> 21) & 0xF = 4
    CHECK(mad.ilu == IluOp::Nop);
    check_source(mad.a, RegType::Temp, 12, {0, 1, 2, 3}, false);
    check_source(mad.b, RegType::Temp, 1, {0, 0, 0, 0}, false);     // r1.xxxx: B temp (0xC400286C >> 13) & 0xF = 1
    check_source(mad.c, RegType::Constant, 59, {0, 1, 2, 3}, false);   // c[-37], C mux (0x3070E801 >> 28) & 3 = 3
    CHECK(mad.constant_index == -37);
    CHECK_FALSE(mad.relative);
    CHECK(mad.mac_temp == 7);
    CHECK(mad.mac_temp_mask == 0);
    CHECK(mad.ilu_temp_mask == 0);
    CHECK(mad.output == Output::Pos);
    CHECK_FALSE(mad.output_from_ilu);
    CHECK(mad.output_mask == 0xE);
    CHECK(mad.final);
}

TEST_CASE("MAC and ILU opcode fields decode to their opcodes") {
    for (uint32_t op = 0; op <= 13; ++op) {
        CAPTURE(op);
        Fields f;
        f.mac = op;
        CHECK(decode_one(f).mac == MacOp(op));
    }
    for (uint32_t op = 0; op <= 7; ++op) {
        CAPTURE(op);
        Fields f;
        f.ilu = op;
        CHECK(decode_one(f).ilu == IluOp(op));
    }
}

TEST_CASE("each source's swizzle, negation, register file and index") {
    Fields f;
    f.mac = kMacMad;   // reads A, B and C
    f.a_swizzle = 0xE4;  // 11 10 01 00: x <- w, y <- z, z <- y, w <- x
    f.a_neg = 1;
    f.a_temp = 11;
    f.b_mux = kMuxInput;
    f.input = 7;
    f.b_swizzle = 0x4E;  // 01 00 11 10: y x w z
    f.c_mux = kMuxConstant;
    f.constant = 0;      // c[-96]
    f.c_swizzle = 0x93;  // 10 01 00 11: z y x w
    f.c_neg = 1;
    const Instruction ins = decode_one(f);
    check_source(ins.a, RegType::Temp, 11, {3, 2, 1, 0}, true);
    check_source(ins.b, RegType::Input, 7, {1, 0, 3, 2}, false);
    check_source(ins.c, RegType::Constant, 0, {2, 1, 0, 3}, true);
    CHECK(ins.input_index == 7);
    CHECK(ins.constant_index == -96);

    f.constant = 191;    // the last field value is c[95]
    CHECK(decode_one(f).constant_index == 95);
}

TEST_CASE("C's temp register is split between D2 bits 0-1 and D3 bits 30-31") {
    Fields f;
    f.ilu = kIluMov;   // the ILU reads C
    f.c_temp = 9;      // 0b10'01
    const std::array<uint32_t, 4> words = encode(f);
    CHECK((words[2] & 3) == 2);    // the high two bits
    CHECK((words[3] >> 30) == 1);  // the low two bits
    CHECK(decode_one(f).c.index == 9);
}

TEST_CASE("a hand-encoded mov oD0, c[a0.x + 11] decodes the relative bit and the output") {
    // D1 0x002D601B = MAC 1 (MOV) << 21 | constant field 107 (11 + 96) << 13 | A swizzle 0x1B.
    // D2 0x0C000000 = A mux 3 (constant) << 26; B and C are unused by MOV (mux 0 is allowed there).
    // D3 0x0000FF9B = output mask 0xF << 12 | ORB 1 << 11 | address 0xF3 (oD0) << 3 | a0-relative 1 << 1 | END 1.
    const std::vector<uint32_t> words = {0x00012078, 0x00000000, 0x002D601B, 0x0C000000, 0x0000FF9B};
    Program p;
    std::string err;
    REQUIRE_MESSAGE(decode(words.data(), words.size(), p, err), err);
    REQUIRE(p.code.size() == 1);
    const Instruction& ins = p.code[0];
    CHECK(ins.mac == MacOp::Mov);
    CHECK(ins.ilu == IluOp::Nop);
    check_source(ins.a, RegType::Constant, 107, {0, 1, 2, 3}, false);
    CHECK(ins.constant_index == 11);
    CHECK(ins.relative);
    CHECK(ins.output == Output::D0);
    CHECK(ins.output_mask == 0xF);
    CHECK_FALSE(ins.output_from_ilu);
    CHECK(ins.mac_temp_mask == 0);
    CHECK(ins.final);
}

TEST_CASE("output addresses map to the NV2A output registers") {
    // Facts §3 "Output register index" (xemu out_reg_name).
    const std::pair<uint32_t, Output> table[] = {
        {0, Output::Pos}, {3, Output::D0},  {4, Output::D1},  {5, Output::Fog},  {6, Output::Pts}, {7, Output::B0},
        {8, Output::B1},  {9, Output::T0},  {10, Output::T1}, {11, Output::T2}, {12, Output::T3}};
    for (const auto& entry : table) {
        CAPTURE(entry.first);
        Fields f;
        f.mac = kMacMov;
        f.out_mask = 0xF;
        f.out_address = output_address(entry.first);
        CHECK(decode_one(f).output == entry.second);
        f.out_address = entry.first;   // only the low four bits name the register (xemu: address & 0xF)
        CHECK(decode_one(f).output == entry.second);
    }
}

TEST_CASE("write masks, OUT_R and the output mux are kept as encoded") {
    Fields f;
    f.mac = kMacMov;
    f.ilu = kIluRsq;
    f.mac_mask = 0x9;      // x, w
    f.out_temp = 5;
    f.ilu_mask = 0x6;      // y, z
    f.out_mask = 0x3;      // z, w
    f.out_address = output_address(9);
    f.out_from_ilu = 1;
    const Instruction ins = decode_one(f);
    CHECK(ins.mac_temp == 5);
    CHECK(ins.mac_temp_mask == 0x9);
    CHECK(ins.ilu_temp_mask == 0x6);
    CHECK(ins.output == Output::T0);
    CHECK(ins.output_mask == 0x3);
    CHECK(ins.output_from_ilu);
}

TEST_CASE("an output whose selected unit is idle writes nothing") {
    // xemu decode_token emits the muxed output write only for a non-NOP op.
    Fields f;
    f.mac = kMacMov;
    f.out_mask = 0xF;
    f.out_address = output_address(3);
    f.out_from_ilu = 1;   // the mux picks the ILU, which is NOP
    const Instruction ins = decode_one(f);
    CHECK(ins.output == Output::None);
    CHECK(ins.output_mask == 0);
}

TEST_CASE("decoding stops at the first END instruction") {
    Fields first;
    first.mac = kMacMov;
    first.final = 1;
    Fields second;
    second.mac = kMacMul;
    const std::vector<uint32_t> words = program({encode(first), encode(second)});
    Program p;
    std::string err;
    REQUIRE(decode(words.data(), words.size(), p, err));
    CHECK(p.code.size() == 1);   // the NV2A stops at END; so does xemu's decoder
}

TEST_CASE("a malformed program header or length is refused") {
    CHECK(decode_error({}) == "no program header");
    CHECK(decode_error({0x00017378, 0, 0, 0, 1}) == "program type 0x7378 is not supported (only 0x2078, xvs)");
    CHECK(decode_error({0x00002078}) == "the header promises no instructions");
    CHECK(decode_error({0x00022078, 0, 0, 0, 1}) ==
          "the header promises 2 instructions (9 dwords) but the program has 5");
}

TEST_CASE("instructions the NV2A cannot execute are refused, naming the instruction") {
    Fields bad_op;
    bad_op.mac = 14;   // 14 and 15 are not NV2A MAC opcodes
    bad_op.final = 1;
    CHECK(decode_error(program({encode(bad_op)})) == "instruction 0: MAC opcode 14 is not an NV2A opcode");

    Fields good;
    good.mac = kMacMov;
    CHECK(decode_error(program({encode(good), encode(bad_op)})) == "instruction 1: MAC opcode 14 is not an NV2A opcode");

    Fields mux0;
    mux0.mac = kMacMul;   // reads A and B
    mux0.b_mux = 0;
    mux0.final = 1;
    CHECK(decode_error(program({encode(mux0)})) ==
          "instruction 0: source B uses register mux 0, which selects no register file");

    Fields read13;
    read13.mac = kMacMov;
    read13.a_temp = 13;
    read13.final = 1;
    CHECK(decode_error(program({encode(read13)})) == "instruction 0: source A reads r13; the NV2A has r0-r12");

    Fields write13;
    write13.mac = kMacMov;
    write13.mac_mask = 0xF;
    write13.out_temp = 13;
    write13.final = 1;
    CHECK(decode_error(program({encode(write13)})) == "instruction 0: writes r13; the NV2A has r0-r12");

    Fields constant_write;
    constant_write.mac = kMacMov;
    constant_write.out_mask = 0xF;
    constant_write.out_is_register = 0;
    constant_write.out_address = 0x10;
    constant_write.final = 1;
    CHECK(decode_error(program({encode(constant_write)})) ==
          "instruction 0: writes a constant register, which only vertex state shaders do");

    Fields no_register;
    no_register.mac = kMacMov;
    no_register.out_mask = 0xF;
    no_register.out_address = output_address(1);
    no_register.final = 1;
    CHECK(decode_error(program({encode(no_register)})) ==
          "instruction 0: writes output address 0xF1, which is no output register");

    Fields arl_output;
    arl_output.mac = kMacArl;
    arl_output.out_mask = 0xF;
    arl_output.out_address = output_address(9);
    arl_output.final = 1;
    CHECK(decode_error(program({encode(arl_output)})) == "instruction 0: ARL cannot write an output register");

    Fields no_end;
    no_end.mac = kMacMov;
    CHECK(decode_error(program({encode(no_end)})) == "no instruction has the END bit");
}
