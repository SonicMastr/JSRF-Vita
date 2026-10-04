// The NV2A vertex-program interpreter (spec M3b §4.5, §5.1; facts note §4): one test per opcode and per rule, with
// values worked out by hand, then a whole program shaped like vs144 run from hand-encoded microcode.
#include <doctest/doctest.h>
#include <xshader/xshader.h>

#include <cmath>
#include <limits>
#include <string>
#include <vector>

#include "microcode_builder.h"

using namespace xshader;

namespace {

const float kInf = std::numeric_limits<float>::infinity();
const float kNaN = std::numeric_limits<float>::quiet_NaN();

// Write masks in the NV2A bit order (facts §3).
constexpr uint8_t kX = 8, kY = 4, kZ = 2, kW = 1, kXYZW = 15;

// Sources, written the way the assembly reads: r(2, "xxyy"), v(0), c(5, "zzzz"), neg(...).
void set_swizzle(Source& s, const char* swizzle) {
    for (int k = 0; k < 4; ++k)
        s.swizzle[k] = uint8_t(swizzle[k] == 'x' ? 0 : swizzle[k] == 'y' ? 1 : swizzle[k] == 'z' ? 2 : 3);
}
Source r(int index, const char* swizzle = "xyzw") {
    Source s;
    s.type = RegType::Temp;
    s.index = uint8_t(index);
    set_swizzle(s, swizzle);
    return s;
}
Source v(int index, const char* swizzle = "xyzw") {
    Source s;
    s.type = RegType::Input;
    s.index = uint8_t(index);
    set_swizzle(s, swizzle);
    return s;
}
Source c(int reg, const char* swizzle = "xyzw") {
    Source s;
    s.type = RegType::Constant;
    s.index = uint8_t(reg + 96);
    set_swizzle(s, swizzle);
    return s;
}
Source neg(Source s) {
    s.negate = true;
    return s;
}

// An NV2A instruction has one constant slot and one input slot (facts §3); copy them from the sources that name one.
Instruction with_slots(Instruction ins) {
    for (const Source* s : {&ins.a, &ins.b, &ins.c}) {
        if (s->type == RegType::Constant) ins.constant_index = int(s->index) - 96;
        if (s->type == RegType::Input) ins.input_index = s->index;
    }
    return ins;
}
// A MAC op writing temp `dst` with `mask`.
Instruction mac(MacOp op, int dst, uint8_t mask, Source a, Source b = {}, Source cc = {}) {
    Instruction ins;
    ins.mac = op;
    ins.a = a;
    ins.b = b;
    ins.c = cc;
    ins.mac_temp = uint8_t(dst);
    ins.mac_temp_mask = mask;
    return with_slots(ins);
}
// A MAC op writing an output register instead.
Instruction mac_out(MacOp op, Output o, uint8_t mask, Source a, Source b = {}, Source cc = {}) {
    Instruction ins = mac(op, 0, 0, a, b, cc);
    ins.output = o;
    ins.output_mask = mask;
    return ins;
}
// An ILU op alone, writing temp `dst` (a lone ILU writes r[OUT_R]).
Instruction ilu(IluOp op, int dst, uint8_t mask, Source cc) {
    Instruction ins;
    ins.ilu = op;
    ins.c = cc;
    ins.mac_temp = uint8_t(dst);
    ins.ilu_temp_mask = mask;
    return with_slots(ins);
}
// An ILU op alone, writing an output register.
Instruction ilu_out(IluOp op, Output o, uint8_t mask, Source cc) {
    Instruction ins = ilu(op, 0, 0, cc);
    ins.output = o;
    ins.output_mask = mask;
    ins.output_from_ilu = true;
    return ins;
}
Instruction arl(Source a) {
    Instruction ins;
    ins.mac = MacOp::Arl;
    ins.a = a;
    return with_slots(ins);
}
Instruction relative(Instruction ins) {
    ins.relative = true;
    return ins;
}

// One vertex's constants and inputs, and a runner that marks the last instruction END and expects run() to succeed.
struct Machine {
    float constants[192][4] = {};
    VertexIn in;

    void set_c(int reg, float x, float y, float z, float w) {
        float* p = constants[reg + 96];
        p[0] = x;
        p[1] = y;
        p[2] = z;
        p[3] = w;
    }
    void set_v(int reg, float x, float y, float z, float w) {
        float* p = in.v[reg];
        p[0] = x;
        p[1] = y;
        p[2] = z;
        p[3] = w;
    }
    VertexOut execute(std::vector<Instruction> code) {
        code.back().final = true;
        Program p;
        p.code = code;
        VertexOut out;
        const char* unsupported = nullptr;
        REQUIRE(xshader::run(p, constants, in, out, &unsupported));
        return out;
    }
    // The name run() reports for a program it refuses.
    std::string refused(Instruction ins) {
        ins.final = true;
        Program p;
        p.code = {ins};
        VertexOut out;
        const char* unsupported = nullptr;
        CHECK_FALSE(xshader::run(p, constants, in, out, &unsupported));
        return unsupported ? unsupported : "";
    }
};

void check4(const float* got, float x, float y, float z, float w) {
    CHECK(got[0] == x);
    CHECK(got[1] == y);
    CHECK(got[2] == z);
    CHECK(got[3] == w);
}

}  // namespace

// ---- One test per opcode ----

TEST_CASE("mov copies its source") {
    Machine m;
    m.set_c(5, 1, 2, 3, 4);
    check4(m.execute({mac_out(MacOp::Mov, Output::T0, kXYZW, c(5))}).t[0], 1, 2, 3, 4);
}

TEST_CASE("mul multiplies per component") {
    Machine m;
    m.set_c(5, 1, 2, 3, 4);
    m.set_v(0, 0.5f, -2, 10, 0.25f);
    check4(m.execute({mac_out(MacOp::Mul, Output::T0, kXYZW, c(5), v(0))}).t[0], 0.5f, -4, 30, 1);
}

TEST_CASE("add adds A and C, not B") {
    Machine m;
    m.set_v(0, 1, 2, 3, 4);
    m.set_c(5, 10, 20, 30, 40);
    // B = v0 as well: if add read B, the result would be v0 + v0 = (2, 4, 6, 8).
    check4(m.execute({mac_out(MacOp::Add, Output::T0, kXYZW, v(0), v(0), c(5))}).t[0], 11, 22, 33, 44);
}

TEST_CASE("mad computes A * B + C") {
    Machine m;
    m.set_v(0, 1, 2, 3, 4);
    m.set_c(5, 2, 3, 4, 5);
    m.set_c(6, 0.5f, 0.5f, 0.5f, 0.5f);
    // One constant slot per instruction: r1 = c6 first, then v0 * c5 + r1 = (2.5, 6.5, 12.5, 20.5).
    const VertexOut out =
        m.execute({mac(MacOp::Mov, 1, kXYZW, c(6)), mac_out(MacOp::Mad, Output::T0, kXYZW, v(0), c(5), r(1))});
    check4(out.t[0], 2.5f, 6.5f, 12.5f, 20.5f);
}

TEST_CASE("dp3 and dp4 replicate the dot product") {
    Machine m;
    m.set_v(0, 1, 2, 3, 100);
    m.set_c(5, 4, 5, 6, 100);
    // dp3 ignores w: 1*4 + 2*5 + 3*6 = 32.
    check4(m.execute({mac_out(MacOp::Dp3, Output::T0, kXYZW, v(0), c(5))}).t[0], 32, 32, 32, 32);
    m.set_v(0, 1, 2, 3, 4);
    m.set_c(5, 5, 6, 7, 8);
    // 5 + 12 + 21 + 32 = 70.
    check4(m.execute({mac_out(MacOp::Dp4, Output::T0, kXYZW, v(0), c(5))}).t[0], 70, 70, 70, 70);
}

TEST_CASE("min and max work per component") {
    Machine m;
    m.set_v(0, 1, 5, -3, 0);
    m.set_c(5, 2, 4, -4, 0);
    check4(m.execute({mac_out(MacOp::Min, Output::T0, kXYZW, v(0), c(5))}).t[0], 1, 4, -4, 0);
    check4(m.execute({mac_out(MacOp::Max, Output::T0, kXYZW, v(0), c(5))}).t[0], 2, 5, -3, 0);
}

TEST_CASE("slt and sge give 1.0 or 0.0 per component") {
    Machine m;
    m.set_v(0, 1, 2, 3, -1);
    m.set_c(5, 2, 2, 2, -1);
    check4(m.execute({mac_out(MacOp::Slt, Output::T0, kXYZW, v(0), c(5))}).t[0], 1, 0, 0, 0);
    check4(m.execute({mac_out(MacOp::Sge, Output::T0, kXYZW, v(0), c(5))}).t[0], 0, 1, 1, 1);
}

TEST_CASE("arl floors A.x into a0.x, which offsets relative constant reads") {
    Machine m;
    m.set_c(4, 4, 4, 4, 4);
    m.set_c(7, 7, 7, 7, 7);
    m.set_c(8, 8, 8, 8, 8);
    const std::vector<Instruction> program = {arl(v(0)), relative(mac_out(MacOp::Mov, Output::T0, kXYZW, c(5)))};
    m.set_v(0, 2.7f, 0, 0, 0);    // floor(2.7) = 2: c[2 + 5] = c7
    check4(m.execute(program).t[0], 7, 7, 7, 7);
    m.set_v(0, -0.5f, 0, 0, 0);   // floor(-0.5) = -1: c[-1 + 5] = c4
    check4(m.execute(program).t[0], 4, 4, 4, 4);
    m.set_v(0, 3.0f, 0, 0, 0);    // floor(3) = 3: c8
    check4(m.execute(program).t[0], 8, 8, 8, 8);
}

TEST_CASE("the ILU's mov copies all four components of C") {
    Machine m;
    m.set_c(5, 0.125f, 0.25f, 0.5f, 0.75f);
    check4(m.execute({ilu_out(IluOp::Mov, Output::D0, kXYZW, c(5))}).d0, 0.125f, 0.25f, 0.5f, 0.75f);
}

TEST_CASE("rcc is 1/x clamped to [2^-64, 2^64] by magnitude, keeping the sign") {
    // Facts §4: t = 1/x; t > 0 or t == +0 -> clamp to [2^-64, 2^64]; otherwise -> [-2^64, -2^-64].
    const float big = std::ldexp(1.0f, 64), small = std::ldexp(1.0f, -64);
    struct Case {
        float x, expected;
    };
    const Case cases[] = {{4.0f, 0.25f},  {-4.0f, -0.25f},  {0.0f, big},     {-0.0f, -big},
                          {kInf, small},  {-kInf, -small},  {1e-30f, big},   {-1e30f, -small}};
    for (const Case& k : cases) {
        CAPTURE(k.x);
        Machine m;
        m.set_c(5, k.x, 0, 0, 0);
        check4(m.execute({ilu_out(IluOp::Rcc, Output::T0, kXYZW, c(5, "xxxx"))}).t[0], k.expected, k.expected,
               k.expected, k.expected);
    }
}

TEST_CASE("rsq is 1/sqrt(|x|), with rsq(0) = +inf and rsq(inf) = 0") {
    struct Case {
        float x, expected;
    };
    const Case cases[] = {{4.0f, 0.5f}, {-4.0f, 0.5f}, {0.0f, kInf}, {-0.0f, kInf}, {kInf, 0.0f}, {-kInf, 0.0f}};
    for (const Case& k : cases) {
        CAPTURE(k.x);
        Machine m;
        m.set_c(5, k.x, 0, 0, 0);
        check4(m.execute({ilu_out(IluOp::Rsq, Output::T0, kXYZW, c(5, "xxxx"))}).t[0], k.expected, k.expected,
               k.expected, k.expected);
    }
}

TEST_CASE("scalar ILU ops read C's x-swizzle component and replicate the result") {
    Machine m;
    m.set_c(5, 4, 9, 16, 25);
    const float third = 1.0f / std::sqrt(9.0f);   // C.yxzw: the x slot holds c5.y = 9
    check4(m.execute({ilu_out(IluOp::Rsq, Output::T0, kXYZW, c(5, "yxzw"))}).t[0], third, third, third, third);
}

// ---- NV2A rules ----

TEST_CASE("a zero factor makes mul, mad, dp3 and dp4 give +0, even against inf and NaN") {
    Machine m;
    m.set_c(5, 0.0f, -0.0f, 0.0f, 2.0f);
    m.set_v(0, kInf, kNaN, 5.0f, 3.0f);
    const VertexOut out = m.execute({mac_out(MacOp::Mul, Output::T0, kXYZW, c(5), v(0)),
                                     mac_out(MacOp::Dp4, Output::T1, kXYZW, c(5), v(0)),
                                     mac_out(MacOp::Dp3, Output::T2, kXYZW, c(5), v(0)),
                                     mac_out(MacOp::Mad, Output::T3, kXYZW, c(5), v(0), r(0))});
    check4(out.t[0], 0, 0, 0, 6);                // 0*inf, -0*NaN, 0*5 -> +0; 2*3 = 6
    CHECK_FALSE(std::signbit(out.t[0][1]));      // +0, not -0
    check4(out.t[1], 6, 6, 6, 6);                // 0 + 0 + 0 + 6
    check4(out.t[2], 0, 0, 0, 0);                // xyz only
    check4(out.t[3], 0, 0, 0, 6);                // + r0 = 0
}

TEST_CASE("dual issue: the ILU reads a temp before the paired MAC writes it") {
    Machine m;
    m.set_c(5, 4, 1, 1, 1);
    m.set_c(6, 4, 4, 4, 4);
    Instruction pair = mac(MacOp::Mul, 2, kX, r(2), c(6));   // r2.x = r2.x * 4
    pair.ilu = IluOp::Rcc;
    pair.c = r(2, "xxxx");                                    // r1.x = 1 / r2.x
    pair.ilu_temp_mask = kX;
    const VertexOut out = m.execute({mac(MacOp::Mov, 2, kXYZW, c(5)), pair, mac_out(MacOp::Mov, Output::T0, kXYZW, r(1)),
                                     mac_out(MacOp::Mov, Output::T1, kXYZW, r(2))});
    CHECK(out.t[0][0] == 0.25f);   // 1/4: the old r2.x (1/16 would mean the MAC wrote first)
    CHECK(out.t[1][0] == 16.0f);
}

TEST_CASE("dual issue: the MAC reads r1 before the paired ILU writes it") {
    Machine m;
    m.set_c(5, 2, 2, 2, 2);
    Instruction pair = mac(MacOp::Mul, 3, kXYZW, r(1), r(1));   // r3 = r1 * r1
    pair.ilu = IluOp::Rcc;
    pair.c = r(1, "xxxx");                                       // r1 = 1 / r1.x
    pair.ilu_temp_mask = kXYZW;
    const VertexOut out = m.execute({mac(MacOp::Mov, 1, kXYZW, c(5)), pair, mac_out(MacOp::Mov, Output::T0, kXYZW, r(3)),
                                     mac_out(MacOp::Mov, Output::T1, kXYZW, r(1))});
    check4(out.t[0], 4, 4, 4, 4);              // 2 * 2 (0.25 would mean the ILU wrote first)
    check4(out.t[1], 0.5f, 0.5f, 0.5f, 0.5f);
}

TEST_CASE("a paired ILU writes r1 whatever OUT_R says; a lone ILU writes r[OUT_R]") {
    Machine m;
    m.set_c(5, 2, 3, 4, 5);
    Instruction pair = mac(MacOp::Mov, 3, kXYZW, c(5));   // OUT_R = 3
    pair.ilu = IluOp::Rcc;
    pair.c = c(5, "xxxx");
    pair.ilu_temp_mask = kXYZW;
    const VertexOut out =
        m.execute({pair, ilu(IluOp::Rcc, 4, kXYZW, c(5, "xxxx")), mac_out(MacOp::Mov, Output::T0, kXYZW, r(1)),
                   mac_out(MacOp::Mov, Output::T1, kXYZW, r(3)), mac_out(MacOp::Mov, Output::T2, kXYZW, r(4))});
    check4(out.t[0], 0.5f, 0.5f, 0.5f, 0.5f);   // the paired ILU's 1/2 went to r1
    check4(out.t[1], 2, 3, 4, 5);               // r3 holds only the MAC's result
    check4(out.t[2], 0.5f, 0.5f, 0.5f, 0.5f);   // the lone ILU wrote r4 = r[OUT_R]
}

TEST_CASE("a paired MAC write to r1 is dropped") {
    Machine m;
    m.set_c(5, 2, 3, 4, 5);
    Instruction pair = mac(MacOp::Mov, 1, kXYZW, c(5));   // MAC -> r1 ...
    pair.ilu = IluOp::Rcc;                                // ... paired with an ILU: the write is dropped
    pair.c = c(5, "xxxx");
    const VertexOut out = m.execute({pair, mac_out(MacOp::Mov, Output::T0, kXYZW, r(1)), mac(MacOp::Mov, 1, kXYZW, c(5)),
                                     mac_out(MacOp::Mov, Output::T1, kXYZW, r(1))});
    check4(out.t[0], 0, 0, 0, 0);   // r1 untouched
    check4(out.t[1], 2, 3, 4, 5);   // the same MAC write without an ILU lands
}

TEST_CASE("registers start as the NV2A defines them") {
    Machine m;
    m.set_c(5, 9, 9, 9, 9);
    const VertexOut out = m.execute({mac_out(MacOp::Mov, Output::T0, kXYZW, r(5)),
                                     mac_out(MacOp::Mov, Output::T1, kXYZW, r(12)),
                                     relative(mac_out(MacOp::Mov, Output::T2, kXYZW, c(5)))});
    check4(out.t[0], 0, 0, 0, 0);   // temps start at 0
    check4(out.t[1], 0, 0, 0, 1);   // r12 is oPos, and outputs start at (0, 0, 0, 1)
    check4(out.t[2], 9, 9, 9, 9);   // a0 starts at 0: c[0 + 5]
    check4(out.t[3], 0, 0, 0, 1);   // untouched outputs
    check4(out.d0, 0, 0, 0, 1);
    check4(out.d1, 0, 0, 0, 1);
    check4(out.pos, 0, 0, 0, 1);
    CHECK(out.fog == 0.0f);
}

TEST_CASE("relative constant reads outside c[-96..95] read (0, 0, 0, 0)") {
    Machine m;
    m.set_c(95, 1, 2, 3, 4);
    m.set_c(-96, 5, 6, 7, 8);
    const std::vector<Instruction> top = {arl(v(0)), relative(mac_out(MacOp::Mov, Output::T0, kXYZW, c(95)))};
    const std::vector<Instruction> bottom = {arl(v(0)), relative(mac_out(MacOp::Mov, Output::T0, kXYZW, c(-95)))};
    m.set_v(0, 0, 0, 0, 0);
    check4(m.execute(top).t[0], 1, 2, 3, 4);      // slot 0 + 95 + 96 = 191: the last one
    m.set_v(0, 1, 0, 0, 0);
    check4(m.execute(top).t[0], 0, 0, 0, 0);      // slot 192: out of range
    m.set_v(0, 100, 0, 0, 0);
    check4(m.execute(top).t[0], 0, 0, 0, 0);      // slot 291
    m.set_v(0, -1, 0, 0, 0);
    check4(m.execute(bottom).t[0], 5, 6, 7, 8);   // slot -1 - 95 + 96 = 0: the first one
    m.set_v(0, -2, 0, 0, 0);
    check4(m.execute(bottom).t[0], 0, 0, 0, 0);   // slot -1
}

TEST_CASE("r12 and oPos are one register") {
    Machine m;
    m.set_c(5, 1, 2, 3, 4);
    m.set_c(6, 5, 6, 7, 8);
    const VertexOut out = m.execute({mac_out(MacOp::Mov, Output::Pos, kXYZW, c(5)),
                                     mac_out(MacOp::Mov, Output::T0, kXYZW, r(12)), mac(MacOp::Mov, 12, kW, c(6))});
    check4(out.t[0], 1, 2, 3, 4);   // reading r12 reads oPos
    check4(out.pos, 1, 2, 3, 8);    // writing r12.w writes oPos.w
}

TEST_CASE("an output write changes only the components in its mask") {
    Machine m;
    m.set_c(5, 1, 2, 3, 4);
    check4(m.execute({mac_out(MacOp::Mov, Output::T0, kX | kZ, c(5))}).t[0], 1, 0, 3, 1);
}

TEST_CASE("the output mux picks which unit's result reaches the output") {
    Machine m;
    m.set_c(5, 2, 3, 4, 5);
    Instruction both = mac_out(MacOp::Mov, Output::T0, kXYZW, c(5));
    both.ilu = IluOp::Rcc;
    both.c = c(5, "xxxx");
    check4(m.execute({both}).t[0], 2, 3, 4, 5);              // mux 0: the MAC's mov
    both.output_from_ilu = true;
    check4(m.execute({both}).t[0], 0.5f, 0.5f, 0.5f, 0.5f);  // mux 1: the ILU's rcc
}

TEST_CASE("oD0 and oD1 are clamped to [0, 1] with NaN as 1; other outputs are not") {
    Machine m;
    m.set_c(5, -1, 2, kNaN, 0.5f);
    const VertexOut out = m.execute({mac_out(MacOp::Mov, Output::D0, kXYZW, c(5)), mac_out(MacOp::Mov, Output::D1, kXYZW, c(5)),
                                     mac_out(MacOp::Mov, Output::T0, kXYZW, c(5))});
    check4(out.d0, 0, 1, 1, 0.5f);
    check4(out.d1, 0, 1, 1, 0.5f);
    CHECK(out.t[0][0] == -1.0f);
    CHECK(out.t[0][1] == 2.0f);
    CHECK(std::isnan(out.t[0][2]));
}

TEST_CASE("oFog takes the written value's x") {
    Machine m;
    m.set_c(5, 1, 2, 3, 4);
    CHECK(m.execute({ilu_out(IluOp::Mov, Output::Fog, kX, c(5, "zzzz"))}).fog == 3.0f);
}

TEST_CASE("run refuses the opcodes it does not implement, naming them") {
    Machine m;
    CHECK(m.refused(mac_out(MacOp::Dph, Output::T0, kXYZW, v(0), c(5))) == "dph");
    CHECK(m.refused(mac_out(MacOp::Dst, Output::T0, kXYZW, v(0), c(5))) == "dst");
    CHECK(m.refused(ilu_out(IluOp::Rcp, Output::T0, kXYZW, c(5))) == "rcp");
    CHECK(m.refused(ilu_out(IluOp::Exp, Output::T0, kXYZW, c(5))) == "exp");
    CHECK(m.refused(ilu_out(IluOp::Log, Output::T0, kXYZW, c(5))) == "log");
    CHECK(m.refused(ilu_out(IluOp::Lit, Output::T0, kXYZW, c(5))) == "lit");
}

TEST_CASE("run stops at the END instruction") {
    Machine m;
    m.set_c(5, 1, 2, 3, 4);
    m.set_c(6, 5, 6, 7, 8);
    Program p;
    p.code = {mac_out(MacOp::Mov, Output::T0, kXYZW, c(5)), mac_out(MacOp::Mov, Output::T0, kXYZW, c(6))};
    p.code[0].final = true;
    VertexOut out;
    REQUIRE(run(p, m.constants, m.in, out, nullptr));
    check4(out.t[0], 1, 2, 3, 4);
}

TEST_CASE("clamp_away_zero_inf keeps the magnitude in [2^-64, 2^64] and the sign") {
    const float big = std::ldexp(1.0f, 64), small = std::ldexp(1.0f, -64);
    CHECK(clamp_away_zero_inf(8.0f) == 8.0f);
    CHECK(clamp_away_zero_inf(-8.0f) == -8.0f);
    CHECK(clamp_away_zero_inf(0.0f) == small);
    CHECK(clamp_away_zero_inf(-0.0f) == -small);
    CHECK(clamp_away_zero_inf(1e30f) == big);
    CHECK(clamp_away_zero_inf(-kInf) == -big);
    CHECK(std::isnan(clamp_away_zero_inf(kNaN)));
}

// ---- A whole program ----

TEST_CASE("a program shaped like vs144 puts oPos at the hand-computed window position") {
    const std::vector<uint32_t> words = xshader_test::vs144_like_program();
    Program p;
    std::string err;
    REQUIRE_MESSAGE(decode(words.data(), words.size(), p, err), err);
    REQUIRE(p.code.size() == 12);
    Machine m;
    for (const xshader_test::ConstantValue& k : xshader_test::vs144_like_constants()) m.set_c(k.reg, k.x, k.y, k.z, k.w);
    // What xd3d8 writes for the 640x480 viewport {0, 0, 640, 480, 0, 1} with D24S8 (facts §2 worked values).
    m.set_c(-38, 320.0f, -240.0f, 16777215.0f, 0.0f);
    m.set_c(-37, 320.53125f, 240.53125f, 0.0f, 0.0f);
    m.set_v(0, 1, 2, 3, 1);           // FLOAT3 (1, 2, 3), padded with w = 1
    m.set_v(2, 0.25f, 0.75f, 0, 1);   // FLOAT2 (0.25, 0.75)
    VertexOut out;
    const char* unsupported = nullptr;
    REQUIRE(run(p, m.constants, m.in, out, &unsupported));
    // r0 = (1, 2, 3 + 5, 1) = (1, 2, 8, 1); clip = (2*1, 2*2, 0.5*8, 8) = (2, 4, 4, 8): NDC (0.25, 0.5, 0.5).
    // Fix-up mul: oPos.xyz = (2*320, 4*-240, 4*16777215) = (640, -960, 67108860); r1.x = rcc(8) = 0.125, from the
    //   old r12.w (the mul writes only xyz).
    // Fix-up mad: oPos.xyz = (640*0.125 + 320.53125, -960*0.125 + 240.53125, 67108860*0.125 + 0)
    //                      = (400.53125, 120.53125, 8388607.5).
    // Cross-check with the viewport: x = (0.25 + 1) * 320 + 0.53125, y = (1 - 0.5) * 240 + 0.53125,
    // z = 0.5 * 16777215. Every step is exact in float32 (67108860 = 2^26 - 4 is a multiple of the spacing 4).
    check4(out.pos, 400.53125f, 120.53125f, 8388607.5f, 8.0f);   // the tail never writes oPos.w: it stays clip w
    check4(out.d0, 0.5f, 0.25f, 1.0f, 0.75f);                    // c1
    check4(out.t[0], 0.25f, 0.75f, 0.0f, 1.0f);                  // .xy from v2; z, w keep the output default
    CHECK(out.fog == 8.0f);                                      // r0.z
    check4(out.d1, 0, 0, 0, 1);                                  // never written
}
