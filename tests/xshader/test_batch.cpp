// xshader's batch interpreter (spec M3b §4.5 "Cost", risk M3b-R1): prepare() and run_batch() must give exactly what
// run(), the one-vertex reference, gives for every vertex. Each test runs whole programs over many vertices both ways
// and compares every output bit for bit (two NaNs count as equal: no NV2A rule fixes a NaN's payload).
#include <doctest/doctest.h>
#include <xshader/batch.h>
#include <xshader/xshader.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

#include "instruction_builder.h"
#include "microcode_builder.h"

using namespace xshader;
using namespace xshader_test::ops;

TEST_CASE("point-size exports preserve raw masks and dual issue across reused batches") {
    float constants[192][4]{};
    constants[96][0] = -3.25f;
    std::vector<VertexIn> inputs(kBatchLanes * 2 + 3);
    const float values[] = {-0.0f,-4.5f,std::numeric_limits<float>::infinity(),
                            std::numeric_limits<float>::quiet_NaN(),17.25f};
    for (size_t i = 0; i < inputs.size(); ++i) {
        inputs[i].v[0][0] = values[i % 5];
        inputs[i].v[0][1] = 55; inputs[i].v[0][2] = 66; inputs[i].v[0][3] = 77;
    }
    const auto bits = [](float value) {
        uint32_t result; std::memcpy(&result,&value,sizeof result); return result;
    };
    BatchWorkspace workspace;
    std::vector<VertexOut> batch(inputs.size());
    // Include all-zero and non-X masks after calls that populated oPts.x.
    for (unsigned unit = 0; unit < 4; ++unit) {
        for (uint8_t mask = 15;; --mask) {
            CAPTURE(unit); CAPTURE(mask);
            auto instruction = unit == 1 ? ilu_out(IluOp::Mov,Output::Pts,mask,v(0)) :
                                          mac_out(MacOp::Mov,Output::Pts,mask,v(0));
            if (unit >= 2) {
                instruction.ilu = IluOp::Mov; instruction.c = c(0);
                instruction.output_from_ilu = unit == 2;
            }
            instruction.final = true;
            Program program{{instruction}};
            std::vector<float> points(inputs.size() + 2,999);
            REQUIRE(run_batch_with_point_sizes(prepare(program),constants,inputs.data(),inputs.size(),
                    batch.data(),points.data()+1,workspace,nullptr));
            CHECK(points.front() == 999); CHECK(points.back() == 999);
            for (size_t i = 0; i < inputs.size(); ++i) {
                CAPTURE(i);
                VertexOut scalar, ordinary;
                float point = 999;
                REQUIRE(run_with_point_size(program,constants,inputs[i],scalar,point,nullptr));
                REQUIRE(run(program,constants,inputs[i],ordinary,nullptr));
                const auto expected = (mask & kX) ? (unit == 2 ? constants[96][0] : inputs[i].v[0][0]) : 0.0f;
                CHECK(bits(point) == bits(expected));
                CHECK(bits(points[i+1]) == bits(expected));
                CHECK(std::memcmp(&scalar,&ordinary,sizeof scalar) == 0);
                CHECK(std::memcmp(&batch[i],&ordinary,sizeof ordinary) == 0);
            }
            if (!mask) break;
        }
    }
    Program partial{{mac_out(MacOp::Mov,Output::Pts,kX,v(0)),
                     ilu_out(IluOp::Mov,Output::Pts,kY,c(0))}};
    partial.code.back().final = true;
    partial.code.push_back(mac_out(MacOp::Mov,Output::Pts,kX,c(0))); // after END
    std::vector<float> points(inputs.size(),999);
    REQUIRE(run_batch_with_point_sizes(prepare(partial),constants,inputs.data(),inputs.size(),
            batch.data(),points.data(),workspace,nullptr));
    for (size_t i = 0; i < inputs.size(); ++i) {
        VertexOut scalar;
        float point = 999;
        REQUIRE(run_with_point_size(partial,constants,inputs[i],scalar,point,nullptr));
        CHECK(bits(point) == bits(inputs[i].v[0][0]));
        CHECK(bits(points[i]) == bits(inputs[i].v[0][0]));
    }
    // No output write must ignore workspace contents from earlier programs.
    REQUIRE(run_batch_with_point_sizes(prepare({}),constants,inputs.data(),inputs.size(),
            batch.data(),points.data(),workspace,nullptr));
    for (float point : points) CHECK(bits(point) == bits(0.0f));
    VertexOut scalar;
    float point = 999;
    REQUIRE(run_with_point_size({},constants,inputs[0],scalar,point,nullptr));
    CHECK(bits(point) == bits(0.0f));
    REQUIRE(run_batch_with_point_sizes(prepare(partial),constants,nullptr,0,nullptr,nullptr,workspace,nullptr));
}

namespace {

const float kInf = std::numeric_limits<float>::infinity();
const float kNaN = std::numeric_limits<float>::quiet_NaN();

// A small deterministic generator (a 32-bit LCG, Numerical Recipes constants), so every run tests the same values.
struct Lcg {
    uint32_t state = 12345;
    uint32_t next() {
        state = state * 1664525u + 1013904223u;
        return state >> 8;
    }
    float uniform(float lo, float hi) { return lo + (hi - lo) * float(next() & 0xFFFF) / 65535.0f; }
};

bool same(float a, float b) {
    if (std::isnan(a) && std::isnan(b)) return true;
    uint32_t x, y;
    std::memcpy(&x, &a, sizeof x);
    std::memcpy(&y, &b, sizeof y);
    return x == y;   // bit for bit: +0 and -0 differ
}

void check_same4(const float* got, const float* want, const char* what) {
    for (int k = 0; k < 4; ++k) {
        CAPTURE(what);
        CAPTURE(k);
        CAPTURE(got[k]);
        CAPTURE(want[k]);
        CHECK(same(got[k], want[k]));
    }
}

void check_same(const VertexOut& got, const VertexOut& want) {
    check_same4(got.pos, want.pos, "pos");
    check_same4(got.d0, want.d0, "d0");
    check_same4(got.d1, want.d1, "d1");
    for (int t = 0; t < 4; ++t) check_same4(got.t[t], want.t[t], "t");
    CHECK(same(got.fog, want.fog));
}

// Runs `program` over `inputs` with run_batch, then each vertex with run(), and compares them.
void check_batch_matches_run(const Program& program, const float (&constants)[192][4],
                             const std::vector<VertexIn>& inputs) {
    const PreparedProgram prepared = prepare(program);
    BatchWorkspace workspace;
    std::vector<VertexOut> batch(inputs.size());
    const char* unsupported = nullptr;
    REQUIRE(run_batch(prepared, constants, inputs.data(), inputs.size(), batch.data(), workspace, &unsupported));
    for (size_t i = 0; i < inputs.size(); ++i) {
        CAPTURE(i);
        VertexOut reference;
        REQUIRE(run(program, constants, inputs[i], reference, nullptr));
        check_same(batch[i], reference);
    }
}

// Every constant slot gets a value in [-2, 2], so any read, relative ones included, picks up something distinct.
void fill_constants(float (&constants)[192][4], Lcg& rng) {
    for (float(&slot)[4] : constants)
        for (float& value : slot) value = rng.uniform(-2.0f, 2.0f);
}

void set_c(float (&constants)[192][4], int reg, float x, float y, float z, float w) {
    float* p = constants[reg + 96];
    p[0] = x;
    p[1] = y;
    p[2] = z;
    p[3] = w;
}

// The viewport registers xd3d8 writes for 640x480 with D24S8 (facts §2 worked values).
void set_viewport_constants(float (&constants)[192][4]) {
    set_c(constants, -38, 320.0f, -240.0f, 16777215.0f, 0.0f);
    set_c(constants, -37, 320.53125f, 240.53125f, 0.0f, 0.0f);
}

// The XDK's fix-up pair, decoded from its real words (facts §2), to end hand-built programs the way the game's do.
std::vector<Instruction> xdk_fixup() {
    const std::vector<uint32_t> words = xshader_test::program({xshader_test::kFixupMul, xshader_test::kFixupMad});
    Program p;
    std::string err;
    REQUIRE_MESSAGE(decode(words.data(), words.size(), p, err), err);
    return p.code;
}

// A program shaped like the game's skinned shaders (facts §4 "PBYTE4"), plus one use of every other implemented op
// and rule, so a single comparison covers them all:
//   - a0 from the bone byte (v1.x * c0.x = 1024 before ARL) and relative reads c[a0.x + 11..14], some out of range;
//   - dp4 / dp3 against the bone matrix, a normal normalised with a lone RSQ, a light term with MAX and MAD;
//   - SLT, SGE, MIN, ADD with negated and swizzled sources, partial masks;
//   - dual issue: a paired ILU (to r1), a paired MAC write to r1 that is dropped, an ILU result muxed to an output;
//   - oD0 / oD1 (clamped), oT0-oT3, oFog, and oPos through r12, ending with the XDK fix-up.
Program skinning_program() {
    std::vector<Instruction> code = {
        mac(MacOp::Mul, 2, kX, v(1, "xxxx"), c(0, "xxxx")),                 // r2.x = bone byte * 1024
        arl(r(2, "xxxx")),                                                  // a0.x = floor(r2.x)
        relative(mac(MacOp::Dp4, 0, kX, v(0), c(11))),                      // r0 = bone matrix * v0
        relative(mac(MacOp::Dp4, 0, kY, v(0), c(12))),
        relative(mac(MacOp::Dp4, 0, kZ, v(0), c(13))),
        relative(mac(MacOp::Dp4, 0, kW, v(0), c(14))),
        relative(mac(MacOp::Dp3, 3, kX, v(3), c(11))),                      // r3 = bone matrix * normal
        relative(mac(MacOp::Dp3, 3, kY, v(3), c(12))),
        relative(mac(MacOp::Dp3, 3, kZ, v(3), c(13))),
        mac(MacOp::Dp3, 4, kX, r(3), r(3)),                                 // r4.x = |r3|^2
        ilu(IluOp::Rsq, 5, kXYZW, r(4, "xxxx")),                            // lone ILU: r5 = rsq(r4.x)
        mac(MacOp::Mul, 3, kX | kY | kZ, r(3), r(5, "xxxx")),               // normalise
        mac(MacOp::Mov, 7, kXYZW, c(23)),                                   // r7 = c23 (one constant per instruction)
        mac(MacOp::Dp3, 6, kX, r(3), c(20)),                                // r6.x = n . light
        mac(MacOp::Max, 6, kX, r(6), neg(c(21, "wzyx"))),                   // clamp with a negated, swizzled constant
        mac_out(MacOp::Mad, Output::D0, kX | kY | kZ, r(6, "xxxx"), c(22), r(7)),
        mac(MacOp::Slt, 8, kXYZW, v(0), c(24)),
        mac(MacOp::Sge, 9, kXYZW, neg(v(0, "yxwz")), c(24)),
        mac(MacOp::Min, 10, kX | kY, r(8), neg(r(9, "zzxy"))),
        mac_out(MacOp::Add, Output::T0, kXYZW, v(2, "yxyx"), {}, neg(c(25))),   // ADD reads A and C
        mac_out(MacOp::Mov, Output::D1, kXYZW, neg(r(10, "xyxy"))),
        ilu_out(IluOp::Mov, Output::Fog, kX, r(0, "zzzz")),
        relative(mac_out(MacOp::Mov, Output::T3, kXYZW, c(-50))),           // relative read below the bones
    };
    // MAC mov to oT1 paired with an ILU rcc (to r1, from r0.w): the output mux picks the ILU's result.
    Instruction paired = mac_out(MacOp::Mov, Output::T1, kX | kY, v(2));
    paired.ilu = IluOp::Rcc;
    paired.c = r(0, "wwww");
    paired.ilu_temp_mask = kXYZW;
    paired.output_from_ilu = true;
    code.push_back(paired);
    // A paired MAC write to r1 (dropped) next to an ILU rsq that does land in r1; then r1 to oT2.
    Instruction dropped = mac(MacOp::Mul, 1, kXYZW, r(0), r(3));
    dropped.ilu = IluOp::Rsq;
    dropped.c = r(1, "xxxx");
    dropped.ilu_temp_mask = kX | kZ;
    code.push_back(dropped);
    code.push_back(mac_out(MacOp::Mov, Output::T2, kXYZW, r(1)));
    // oPos through r12: the MAC writes r12 as a temp, then the fix-up reads and rewrites it.
    code.push_back(mac(MacOp::Mov, 12, kXYZW, r(0)));
    for (const Instruction& ins : xdk_fixup()) code.push_back(ins);
    code.back().final = true;
    Program p;
    p.code = code;
    return p;
}

// Skinning-shaped inputs: v0 a position (w = 1), v1 a PBYTE4 bone byte / 255 (a0 = 4 * byte, so bytes past 44 read
// past c95 and get (0, 0, 0, 0)), v2 coordinates, v3 a normal.
std::vector<VertexIn> skinning_inputs(size_t count, Lcg& rng) {
    std::vector<VertexIn> inputs(count);
    for (VertexIn& in : inputs) {
        for (int k = 0; k < 3; ++k) in.v[0][k] = rng.uniform(-10.0f, 10.0f);
        in.v[0][3] = 1.0f;
        in.v[1][0] = float(rng.next() & 0xFF) / 255.0f;
        in.v[1][3] = 1.0f;
        in.v[2][0] = rng.uniform(0.0f, 1.0f);
        in.v[2][1] = rng.uniform(0.0f, 1.0f);
        in.v[2][3] = 1.0f;
        for (int k = 0; k < 3; ++k) in.v[3][k] = rng.uniform(-1.0f, 1.0f);
        in.v[3][3] = 1.0f;
    }
    return inputs;
}

}  // namespace

TEST_CASE("run_batch matches run on the vs144-like program, across block boundaries") {
    const std::vector<uint32_t> words = xshader_test::vs144_like_program();
    Program p;
    std::string err;
    REQUIRE_MESSAGE(decode(words.data(), words.size(), p, err), err);
    float constants[192][4] = {};
    for (const xshader_test::ConstantValue& k : xshader_test::vs144_like_constants())
        set_c(constants, k.reg, k.x, k.y, k.z, k.w);
    set_viewport_constants(constants);
    Lcg rng;
    // 1, a block exactly, one past it, and several blocks with a partial last one.
    for (const size_t count : {size_t(1), kBatchLanes - 1, kBatchLanes, kBatchLanes + 1, 3 * kBatchLanes + 7}) {
        CAPTURE(count);
        std::vector<VertexIn> inputs(count);
        for (VertexIn& in : inputs) {
            in.v[0][0] = rng.uniform(-50.0f, 50.0f);
            in.v[0][1] = rng.uniform(-50.0f, 50.0f);
            in.v[0][2] = rng.uniform(-50.0f, 50.0f);
            in.v[0][3] = 1.0f;
            in.v[2][0] = rng.uniform(0.0f, 1.0f);
            in.v[2][1] = rng.uniform(0.0f, 1.0f);
            in.v[2][3] = 1.0f;
        }
        check_batch_matches_run(p, constants, inputs);
    }
}

TEST_CASE("run_batch matches run on a skinning-shaped program with relative reads and dual issue") {
    Lcg rng;
    float constants[192][4];
    fill_constants(constants, rng);
    set_c(constants, 0, 1024.0f, 1.0f, 0.0f, 0.5f);   // the game's c0 (facts §4)
    set_viewport_constants(constants);
    check_batch_matches_run(skinning_program(), constants, skinning_inputs(5 * kBatchLanes + 3, rng));
}

TEST_CASE("run_batch matches run on edge values: signed zeros, infinities, NaN, huge, tiny and denormal") {
    const float specials[] = {0.0f, -0.0f, kInf, -kInf, kNaN, 1e30f, -1e30f, 1e-30f, 1e-45f, 1.0f, -1.0f, 0.5f, 3.75f};
    const size_t special_count = sizeof specials / sizeof specials[0];
    Lcg rng;
    float constants[192][4];
    fill_constants(constants, rng);
    // Some constants special too, the bone base among them, so mul0's zero rule meets inf and NaN from both sides.
    for (int slot = 0; slot < 192; slot += 3)
        for (int k = 0; k < 4; ++k) constants[slot][k] = specials[(slot + k) % special_count];
    set_c(constants, 0, 1024.0f, 1.0f, 0.0f, 0.5f);
    set_viewport_constants(constants);
    std::vector<VertexIn> inputs(4 * kBatchLanes);
    for (size_t i = 0; i < inputs.size(); ++i)
        for (int reg = 0; reg < 4; ++reg)
            for (int k = 0; k < 4; ++k) inputs[i].v[reg][k] = specials[(i * 7 + size_t(reg) * 3 + size_t(k)) % special_count];
    check_batch_matches_run(skinning_program(), constants, inputs);
    // Negative and huge bone values push a0 to -1000 / +1000 and NaN: relative reads out of range on both sides.
    for (size_t i = 0; i < inputs.size(); ++i) inputs[i].v[1][0] = specials[i % special_count] * -7.0f;
    check_batch_matches_run(skinning_program(), constants, inputs);
}

TEST_CASE("run_batch retains dual issue and fog with dead exceptional sources") {
    Program p;
    // Neither result is written; exceptional v15 values must not affect outputs.
    p.code.push_back(mac(MacOp::Mul, 0, 0, v(15), c(5)));
    p.code.push_back(mac(MacOp::Mov, 2, kY, neg(v(0, "wzyx"))));
    // A scalar ILU observes just the source's first swizzle, here r2.y.
    p.code.push_back(ilu(IluOp::Rsq, 3, kXYZW, r(2, "yxxx")));
    // Both units read old r3 before the paired ILU overwrites r1. The MAC
    // destination r1 is discarded, but its muxed T0 output remains live.
    Instruction pair = mac_out(MacOp::Mul, Output::T0, kX, r(3), c(6));
    pair.mac_temp = 1;
    pair.mac_temp_mask = kXYZW;
    pair.ilu = IluOp::Mov;
    pair.ilu_temp_mask = kXYZW;
    pair.c = r(3, "wzyx");
    p.code.push_back(pair);
    // Fog consumes result.x even when the binary's output mask names w.
    p.code.push_back(ilu_out(IluOp::Mov, Output::Fog, kW, r(2, "yyyy")));
    p.code.back().final = true;
    float constants[192][4] = {};
    set_c(constants, 5, kInf, 0, kNaN, -0.0f);
    set_c(constants, 6, 2, 3, 4, 5);
    std::vector<VertexIn> inputs(2 * kBatchLanes + 3);
    for (size_t i = 0; i < inputs.size(); ++i) {
        inputs[i].v[0][2] = -float(i + 1);
        inputs[i].v[15][0] = kNaN;
    }
    check_batch_matches_run(p, constants, inputs);
}

TEST_CASE("run_batch rounds dot products to float32 at every step, as run does") {
    // 1 + 2^-24 + 2^-24 is 1 in float32 steps and 1 + 2^-23 if the sum is kept wider (test_interpreter.cpp).
    const float tiny = std::ldexp(1.0f, -24);
    Program p;
    p.code = {mac_out(MacOp::Dp3, Output::T0, kXYZW, v(0), c(5)), mac_out(MacOp::Dp4, Output::T1, kXYZW, v(0), c(5))};
    p.code.back().final = true;
    float constants[192][4] = {};
    set_c(constants, 5, 1, 1, 1, 0);
    std::vector<VertexIn> inputs(kBatchLanes + 1);
    for (VertexIn& in : inputs) {
        in.v[0][0] = 1.0f;
        in.v[0][1] = in.v[0][2] = in.v[0][3] = tiny;
    }
    check_batch_matches_run(p, constants, inputs);
    BatchWorkspace workspace;
    std::vector<VertexOut> out(inputs.size());
    REQUIRE(run_batch(prepare(p), constants, inputs.data(), inputs.size(), out.data(), workspace, nullptr));
    CHECK(out.back().t[0][0] == 1.0f);
    CHECK(out.back().t[1][0] == 1.0f);
}

TEST_CASE("run_batch preserves every destination mask with paired exceptional sources") {
    const MacOp macs[] = {MacOp::Mov, MacOp::Mul, MacOp::Add, MacOp::Mad, MacOp::Dp3,
                         MacOp::Dp4, MacOp::Min, MacOp::Max, MacOp::Slt, MacOp::Sge};
    const IluOp ilus[] = {IluOp::Nop, IluOp::Mov, IluOp::Rcc, IluOp::Rsq};
    const float values[] = {0.0f, -0.0f, kInf, -kInf, kNaN, 1e30f, -1e30f, 1e-45f, 0.5f};
    float constants[192][4] = {};
    set_c(constants, 9, -0.0f, 2, kInf, kNaN);
    std::vector<VertexIn> inputs(kBatchLanes + 1);
    for (size_t i = 0; i < inputs.size(); ++i)
        for (size_t reg = 0; reg < 2; ++reg)
            for (size_t k = 0; k < 4; ++k) inputs[i].v[reg][k] = values[(i + reg * 3 + k) % 9];
    for (MacOp mac_op : macs) for (IluOp ilu_op : ilus) for (uint8_t mask = 1; mask < 16; ++mask) {
        CAPTURE(int(mac_op));
        CAPTURE(int(ilu_op));
        CAPTURE(int(mask));
        for (uint8_t destination : {uint8_t(1), uint8_t(4)}) {
            Program p;
            p.code = {mac(MacOp::Mov, 1, kXYZW, v(0)), mac(MacOp::Mov, 2, kXYZW, v(1))};
            Instruction pair = mac(mac_op, destination, mask, neg(r(1, "wzyx")), c(9), r(2, "yxwz"));
            pair.ilu = ilu_op;
            pair.ilu_temp_mask = uint8_t(15 ^ mask);
            pair.output = Output::T0;
            pair.output_mask = uint8_t((mask << 1 | mask >> 3) & 15);
            pair.output_from_ilu = (mask & 1) != 0;
            p.code.push_back(pair);
            p.code.push_back(mac_out(MacOp::Mov, Output::T1, kXYZW, r(4)));
            p.code.push_back(mac_out(MacOp::Mov, Output::D0, kXYZW, r(1)));
            p.code.push_back(ilu_out(IluOp::Mov, Output::Fog, kW, r(1, "zyxx")));
            p.code.back().final = true;
            check_batch_matches_run(p, constants, inputs);
        }
    }
    Program refused;
    refused.code = {mac(static_cast<MacOp>(14), 0, 0, v(0), c(9))};
    CHECK(prepare(refused).unsupported != nullptr); // Dead results retain unsupported diagnostics.
}

TEST_CASE("run_batch gives the NV2A's start values for registers and outputs the program leaves alone") {
    Program p;
    p.code = {mac_out(MacOp::Mov, Output::T0, kXYZW, r(5)), mac_out(MacOp::Mov, Output::T1, kXYZW, r(12)),
              relative(mac_out(MacOp::Mov, Output::T2, kXYZW, c(5)))};
    p.code.back().final = true;
    float constants[192][4] = {};
    set_c(constants, 5, 9, 9, 9, 9);
    std::vector<VertexIn> inputs(kBatchLanes + 2);
    check_batch_matches_run(p, constants, inputs);
    // And by value, as test_interpreter.cpp's "registers start as the NV2A defines them" states them.
    const PreparedProgram prepared = prepare(p);
    BatchWorkspace workspace;
    VertexOut out[2];
    REQUIRE(run_batch(prepared, constants, inputs.data(), 2, out, workspace, nullptr));
    CHECK(out[1].t[0][0] == 0.0f);
    CHECK(out[1].t[1][3] == 1.0f);
    CHECK(out[1].t[2][0] == 9.0f);
    CHECK(out[1].t[3][3] == 1.0f);
    CHECK(out[1].d1[3] == 1.0f);
    CHECK(out[1].pos[3] == 1.0f);
    CHECK(out[1].fog == 0.0f);
}

TEST_CASE("run_batch uses each block's own values: no state leaks from one block or call to the next") {
    // The first call writes r3 and oT0 from v0; the second runs a program that only reads r3, which must read 0 again.
    Program writes;
    writes.code = {mac(MacOp::Mov, 3, kXYZW, v(0)), mac_out(MacOp::Mov, Output::T0, kXYZW, r(3))};
    writes.code.back().final = true;
    Program reads;
    reads.code = {mac_out(MacOp::Mov, Output::T1, kXYZW, r(3))};
    reads.code.back().final = true;
    float constants[192][4] = {};
    Lcg rng;
    std::vector<VertexIn> inputs(2 * kBatchLanes + 5);
    for (VertexIn& in : inputs)
        for (int k = 0; k < 4; ++k) in.v[0][k] = rng.uniform(1.0f, 2.0f);
    BatchWorkspace workspace;
    std::vector<VertexOut> out(inputs.size());
    REQUIRE(run_batch(prepare(writes), constants, inputs.data(), inputs.size(), out.data(), workspace, nullptr));
    for (size_t i = 0; i < inputs.size(); ++i) CHECK(out[i].t[0][2] == inputs[i].v[0][2]);
    REQUIRE(run_batch(prepare(reads), constants, inputs.data(), inputs.size(), out.data(), workspace, nullptr));
    for (const VertexOut& o : out) {
        CHECK(o.t[1][0] == 0.0f);
        CHECK(o.t[0][0] == 0.0f);   // oT0 is not written by this program: (0, 0, 0, 1)
        CHECK(o.t[0][3] == 1.0f);
    }
}

TEST_CASE("run_batch refuses the opcodes run refuses, with the same name, and stops at END as run does") {
    float constants[192][4] = {};
    std::vector<VertexIn> inputs(3);
    std::vector<VertexOut> out(3);
    BatchWorkspace workspace;
    const Instruction refused[] = {mac_out(static_cast<MacOp>(14), Output::T0, kXYZW, v(0), c(5)),
                                   ilu_out(static_cast<IluOp>(8), Output::T0, kXYZW, c(5))};
    for (const Instruction& bad : refused) {
        Program p;
        p.code = {mac_out(MacOp::Mov, Output::T1, kXYZW, v(0)), bad};
        p.code.back().final = true;
        VertexOut reference;
        const char* want = nullptr;
        REQUIRE_FALSE(run(p, constants, inputs[0], reference, &want));
        const char* got = nullptr;
        CHECK_FALSE(run_batch(prepare(p), constants, inputs.data(), inputs.size(), out.data(), workspace, &got));
        REQUIRE(got != nullptr);
        CHECK(std::string(got) == std::string(want));
    }
    // An unimplemented op after END is never reached, by run or by run_batch.
    Program after_end;
    after_end.code = {mac_out(MacOp::Mov, Output::T0, kXYZW, v(0)), refused[0]};
    after_end.code[0].final = true;
    CHECK(run_batch(prepare(after_end), constants, inputs.data(), inputs.size(), out.data(), workspace, nullptr));
    check_batch_matches_run(after_end, constants, inputs);
}

TEST_CASE("run_batch refreshes repeated, swizzled and negated constants every call") {
    Program p;
    p.code = {mac(MacOp::Mov, 2, kX, c(5)), mac(MacOp::Mov, 2, kY, c(5)),
              mac_out(MacOp::Mad, Output::T0, kXYZW, c(5), c(5), c(5)),
              mac_out(MacOp::Mov, Output::T1, kXYZW, c(5, "wzyx")),
              mac_out(MacOp::Mov, Output::T2, kXYZW, neg(c(5))),
              mac_out(MacOp::Mov, Output::T3, kXYZW, c(6)),
              mac_out(MacOp::Mov, Output::Pos, kXYZW, r(2))};
    p.code.back().final = true;
    const PreparedProgram prepared = prepare(p);
    std::vector<VertexIn> inputs(2 * kBatchLanes + 3);
    std::vector<VertexOut> out(inputs.size());
    BatchWorkspace workspace;
    float constants[192][4] = {};
    for (int call = 0; call < 2; ++call) {
        set_c(constants, 5, call ? -0.0f : 2.0f, call ? kNaN : -3.0f, call ? kInf : 4.0f, 0.5f);
        set_c(constants, 6, -1.0f, float(call), 0.0f, std::numeric_limits<float>::denorm_min());
        REQUIRE(run_batch(prepared, constants, inputs.data(), inputs.size(), out.data(), workspace, nullptr));
        for (size_t i = 0; i < inputs.size(); ++i) {
            VertexOut reference;
            REQUIRE(run(p, constants, inputs[i], reference, nullptr));
            check_same(out[i], reference);
        }
    }
}

TEST_CASE("run_batch executes every NV2A opcode across tails and exceptional inputs") {
    float constants[192][4]{};
    set_c(constants, 5, .75f, -.5f, 4, 0);
    const float values[] = {0, -0.0f, .25f, -4, 1, 127.99609375f, -200,
        std::numeric_limits<float>::min(), std::numeric_limits<float>::denorm_min(), kInf, -kInf, kNaN};
    std::vector<VertexIn> inputs(2 * kBatchLanes + 3);
    for (size_t i = 0; i < inputs.size(); ++i)
        for (unsigned c = 0; c < 4; ++c) inputs[i].v[0][c] = values[(i + c) % (sizeof values / sizeof values[0])];
    for (MacOp op : {MacOp::Dph, MacOp::Dst}) {
        auto ins = mac_out(op, Output::T0, kXYZW, neg(v(0, "wzyx")), c(5));
        ins.final = true;
        check_batch_matches_run(Program{{ins}}, constants, inputs);
    }
    for (IluOp op : {IluOp::Rcp, IluOp::Exp, IluOp::Log, IluOp::Lit}) {
        auto ins = ilu_out(op, Output::T0, kXYZW, neg(v(0, "wzyx")));
        ins.final = true;
        check_batch_matches_run(Program{{ins}}, constants, inputs);
        // Both units snapshot old r1; the paired MAC's r1 write is dropped.
        auto paired = mac(MacOp::Dph, 1, kXYZW, r(1, "wzyx"), c(5));
        paired.ilu = op; paired.c = r(1); paired.ilu_temp_mask = kY | kW;
        paired.output = Output::T2; paired.output_mask = kX | kZ; paired.output_from_ilu = true;
        Program p{{mac(MacOp::Mov, 1, kXYZW, v(0)), paired, mac_out(MacOp::Mov, Output::T0, kXYZW, r(1))}};
        p.code.back().final = true;
        check_batch_matches_run(p, constants, inputs);
    }
}

TEST_CASE("run_batch with no vertices succeeds and writes nothing") {
    Program p;
    p.code = {mac_out(MacOp::Mov, Output::T0, kXYZW, v(0))};
    p.code.back().final = true;
    float constants[192][4] = {};
    BatchWorkspace workspace;
    VertexOut untouched;
    untouched.fog = 42.0f;
    CHECK(run_batch(prepare(p), constants, nullptr, 0, &untouched, workspace, nullptr));
    CHECK(untouched.fog == 42.0f);
}
