#include "nv2a_vertex_checks.h"

#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <string>
#include <vector>

#include <rhi/vertex_payload.h>
#include <xshader/xshader.h>

#include "microcode_builder.h"   // tests/xshader: NV2A microcode from field values (facts note §3)
#include "smoke_log.h"

// Each case is one frame: a quad over the whole back buffer drawn by an NV2A program whose oD0 is the same at every
// vertex, read back at the centre. The program's colour reaches the pixel unchanged: stage 0 selects the diffuse colour
// for both colour and alpha, there is no blending, and every case's oD0 lanes are exactly 0 or 1, so the bytes are 0 or
// 255 whatever the rasterizer's rounding.
//
// Three references must agree: the case's hand-worked bytes (from the NV2A rules of the facts note §4: RCC is
// clamp_away_zero_inf(1/x), a zero factor gives +0, ARL floors, a relative read outside c[-96..95] reads zeros, DP4
// sums left to right), xshader::run on the CPU (checked in Collect mode too, so the PC key collector catches a case
// whose hand-worked bytes are wrong), and the pixel the device drew (exact, no tolerance).
//
// Why these cases (spec M17-D9 "Parallel mode", the 2026-10-17 cycle tuning): the bounded Cg's nv_mul and nv_mulf test a
// factor or product against zero with a select that psp2cgc compiles to cmov.eqzero, so a -0 factor must still count as
// zero (else -0 x 3 = -0 and RCC turns the sign into +-2^64); nv_rcp maps +-0 to the uploaded infinities by the sign of
// the hardware's 1/x; RCC clamps the infinity it gets for a zero and the colour clamp maps -inf to 0, each after a NaN
// test that must not mistake an infinity for a NaN; the bounded relative read uses a padded constant buffer with a
// zero row at each end; and the bounded program is compiled with fast math off so a DP4 keeps the NV2A's left-to-right
// sum. Every case runs in both lowerings unless a binding is unbounded; a differing pixel is logged and the family goes
// on, so one run lists every case that differs.

namespace {
using namespace rhi;
namespace xt = xshader_test;
using Color = std::array<uint8_t, 4>;

// Opcodes the builder does not name (facts note §3 opcode tables: MAC 12 SGE, ILU 2 RCP).
constexpr uint32_t kMacSge = 12, kIluRcp = 2;
// Output register numbers (facts note §3: oPos 0, oD0 3).
constexpr uint32_t kOutPos = 0, kOutD0 = 3;
// Temp write masks (x = 8, y = 4, z = 2, w = 1).
constexpr uint32_t kX = 8, kY = 4, kZ = 2, kW = 1;
// 2^-64: RCC's result for a zero, 2^64 with the zero's sign, times this is exactly -+1 (facts note §4 "rcc").
constexpr float kInverse64 = 5.42101086242752217e-20f;

// One NV2A instruction's source: a temp, an input or a constant register, swizzled and maybe negated.
struct Src {
    uint32_t mux = xt::kMuxTemp;
    uint32_t index = 0;            // temp number, input number, or constant register -96..95 (as unsigned + 96 below)
    int constant = 0;
    uint32_t swizzle = xt::kXYZW;
    bool negate = false;
};
Src temp(uint32_t index, uint32_t swizzle = xt::kXYZW) { return {xt::kMuxTemp, index, 0, swizzle, false}; }
Src input(uint32_t index, uint32_t swizzle = xt::kXYZW) { return {xt::kMuxInput, index, 0, swizzle, false}; }
Src constant(int reg, uint32_t swizzle = xt::kXYZW) { return {xt::kMuxConstant, 0, reg, swizzle, false}; }
Src neg(Src s) { s.negate = true; return s; }

// Puts a source in slot a, b or c of `f`, naming its register in the instruction's one input or constant slot.
void place(xt::Fields& f, char slot, const Src& s) {
    uint32_t* mux = slot == 'a' ? &f.a_mux : slot == 'b' ? &f.b_mux : &f.c_mux;
    uint32_t* swizzle = slot == 'a' ? &f.a_swizzle : slot == 'b' ? &f.b_swizzle : &f.c_swizzle;
    uint32_t* negate = slot == 'a' ? &f.a_neg : slot == 'b' ? &f.b_neg : &f.c_neg;
    uint32_t* temp_index = slot == 'a' ? &f.a_temp : slot == 'b' ? &f.b_temp : &f.c_temp;
    *mux = s.mux;
    *swizzle = s.swizzle;
    *negate = s.negate ? 1 : 0;
    if (s.mux == xt::kMuxTemp) *temp_index = s.index;
    if (s.mux == xt::kMuxInput) f.input = s.index;
    if (s.mux == xt::kMuxConstant) f.constant = uint32_t(s.constant + 96);
}

// A MAC op writing temp `dst` with `mask`. `b` is the second operand: the NV2A's ADD takes it from slot C (ADD is
// A + C, facts note §3), the other two-operand ops from slot B; MAD reads A, B and C.
std::array<uint32_t, 4> mac_temp(uint32_t op, uint32_t dst, uint32_t mask, Src a, Src b = {}, Src c = {}) {
    xt::Fields f;
    f.mac = op;
    place(f, 'a', a);
    if (op == xt::kMacAdd) place(f, 'c', b);
    else if (op != xt::kMacMov && op != xt::kMacArl) place(f, 'b', b);
    if (op == xt::kMacMad) place(f, 'c', c);
    f.mac_mask = mask;
    f.out_temp = dst;
    return xt::encode(f);
}
// A MAC op writing output register `out` (all four lanes).
std::array<uint32_t, 4> mac_out(uint32_t op, uint32_t out, Src a, Src b = {}, bool relative = false, bool last = false) {
    xt::Fields f;
    f.mac = op;
    place(f, 'a', a);
    if (op != xt::kMacMov) place(f, 'b', b);
    f.out_mask = 15;
    f.out_address = xt::output_address(out);
    f.relative = relative ? 1 : 0;
    f.final = last ? 1 : 0;
    return xt::encode(f);
}
// ARL a0.x, source.x.
std::array<uint32_t, 4> arl(Src a) {
    xt::Fields f;
    f.mac = xt::kMacArl;
    place(f, 'a', a);
    return xt::encode(f);
}
// An ILU op writing r<dst>.<mask> from `source` (the ILU reads slot c; an ILU without a MAC writes r[OUT_R], facts
// note §3).
std::array<uint32_t, 4> ilu(uint32_t op, uint32_t dst, uint32_t mask, Src c) {
    xt::Fields f;
    f.ilu = op;
    place(f, 'c', c);
    f.out_temp = dst;
    f.ilu_mask = mask;
    return xt::encode(f);
}
std::array<uint32_t, 4> rcc(uint32_t dst, uint32_t mask, Src c) { return ilu(xt::kIluRcc, dst, mask, c); }
// mov oPos, v0 (END): v0 holds window coordinates, which the renderer's tail turns into clip space.
std::array<uint32_t, 4> position_end() { return mac_out(xt::kMacMov, kOutPos, input(0), {}, false, true); }

// RCC of each lane of temp `from` into r1, then oD0 = r1 x c[1] (c[1] = -2^-64): +0 gives 0, -0 gives 1.
void zero_signs_to_colour(std::vector<std::array<uint32_t, 4>>& code, uint32_t from) {
    code.push_back(rcc(1, kX, temp(from, xt::kXXXX)));
    code.push_back(rcc(1, kY, temp(from, xt::kYYYY)));
    code.push_back(rcc(1, kZ, temp(from, xt::kZZZZ)));
    code.push_back(rcc(1, kW, temp(from, xt::kWWWW)));
    code.push_back(mac_out(xt::kMacMul, kOutD0, temp(1), constant(-95)));
}

std::vector<uint32_t> words_of(const std::vector<std::array<uint32_t, 4>>& code) {
    std::vector<uint32_t> words = {uint32_t(code.size()) << 16 | 0x2078};   // XVS header: type 0x2078, count (facts §3)
    for (const auto& ins : code) words.insert(words.end(), ins.begin(), ins.end());
    return words;
}

struct Case {
    std::string name;
    std::vector<uint32_t> words;
    std::shared_ptr<std::array<std::array<float, 4>, 192>> constants;   // c[-96..95] at +96
    std::array<float, 4> v1{};                                          // the same at every vertex
    Color intended{};                                                    // hand-worked bytes
};

using Constants = std::array<std::array<float, 4>, 192>;
std::shared_ptr<Constants> zero_constants() {
    auto c = std::make_shared<Constants>();
    for (auto& row : *c) row = {0, 0, 0, 0};
    for (float& lane : (*c)[1]) lane = -kInverse64;   // c[-95]: the sign probe's scale
    return c;
}
void set(Constants& c, int reg, float x, float y, float z, float w) { c[size_t(reg + 96)] = {x, y, z, w}; }

std::vector<Case> cases() {
    const float inf = std::numeric_limits<float>::infinity();
    const float nan = std::numeric_limits<float>::quiet_NaN();
    std::vector<Case> all;

    // Colours of infinities: oD0 is clamped to [0, 1] with only a NaN made 1 (facts note §4 "Output clamps"), so
    // (+inf, -inf, 2, -2) is (1, 0, 1, 0): bytes (255, 0, 255, 0). Strict only (the constants are not bounded).
    {
        std::vector<std::array<uint32_t, 4>> code;
        code.push_back(mac_out(xt::kMacMov, kOutD0, constant(-89)));
        code.push_back(position_end());
        Case c{"colour of infinities", words_of(code), zero_constants(), {}, {255, 0, 255, 0}};
        set(*c.constants, -89, inf, -inf, 2.0f, -2.0f);
        all.push_back(std::move(c));
    }
    // RCP of zeros is an infinity of the zero's sign (no clamp, unlike RCC): rcp r1 of (+0, -0, 1, -1) is
    // (+inf, -inf, 1, -1), whose colours are (1, 0, 1, 0): bytes (255, 0, 255, 0).
    {
        std::vector<std::array<uint32_t, 4>> code;
        code.push_back(ilu(kIluRcp, 1, kX, constant(-96, xt::kXXXX)));
        code.push_back(ilu(kIluRcp, 1, kY, constant(-96, xt::kYYYY)));
        code.push_back(ilu(kIluRcp, 1, kZ, constant(-88, xt::kXXXX)));
        code.push_back(ilu(kIluRcp, 1, kW, constant(-88, xt::kYYYY)));
        code.push_back(mac_out(xt::kMacMov, kOutD0, temp(1)));
        code.push_back(position_end());
        Case c{"rcp of zeros", words_of(code), zero_constants(), {}, {255, 0, 255, 0}};
        set(*c.constants, -96, 0.0f, -0.0f, 0.0f, 0.0f);
        set(*c.constants, -88, 1.0f, -1.0f, 0.0f, 0.0f);
        all.push_back(std::move(c));
    }

    // The same infinities as values the bounded lowering cannot prove NaN-free: r2 = r1.xyxy + r1.xyxy with
    // r1 = rcp (+0, -0) is (+inf, -inf, +inf, -inf), the sum of two possible infinities (glsl_vertex.cpp sum_bound: Any),
    // so its colours go through nv_colour's NaN test in both lowerings: bytes (255, 0, 255, 0).
    constexpr uint32_t kXYXY = 0x11;   // swizzle x, y, x, y (2 bits a lane, x in bits 6-7)
    {
        std::vector<std::array<uint32_t, 4>> code;
        code.push_back(ilu(kIluRcp, 1, kX, constant(-96, xt::kXXXX)));
        code.push_back(ilu(kIluRcp, 1, kY, constant(-96, xt::kYYYY)));
        code.push_back(mac_temp(xt::kMacAdd, 2, 15, temp(1, kXYXY), temp(1, kXYXY)));
        code.push_back(mac_out(xt::kMacMov, kOutD0, temp(2)));
        code.push_back(position_end());
        Case c{"colour of summed infinities", words_of(code), zero_constants(), {}, {255, 0, 255, 0}};
        set(*c.constants, -96, 0.0f, -0.0f, 0.0f, 0.0f);
        all.push_back(std::move(c));
    }
    // RCC of zeros the bounded lowering cannot prove NaN-free (the reciprocals of r2 above, +0 and -0), so both
    // lowerings use nv_rcc with its NaN test on the reciprocal (an infinity):
    //   rcc r4.x, r3.x   rcc r4.y, r3.y   rcc r4.z, -r3.x   rcc r4.w, -r3.y   (r3 = rcp r2 = (+0, -0))
    // is (2^64, -2^64, -2^64, 2^64), times -2^-64 is (-1, 1, 1, -1): bytes (0, 255, 255, 0).
    {
        std::vector<std::array<uint32_t, 4>> code;
        code.push_back(ilu(kIluRcp, 1, kX, constant(-96, xt::kXXXX)));
        code.push_back(ilu(kIluRcp, 1, kY, constant(-96, xt::kYYYY)));
        code.push_back(mac_temp(xt::kMacAdd, 2, 15, temp(1, kXYXY), temp(1, kXYXY)));
        code.push_back(ilu(kIluRcp, 3, kX, temp(2, xt::kXXXX)));
        code.push_back(ilu(kIluRcp, 3, kY, temp(2, xt::kYYYY)));
        code.push_back(rcc(4, kX, temp(3, xt::kXXXX)));
        code.push_back(rcc(4, kY, temp(3, xt::kYYYY)));
        code.push_back(rcc(4, kZ, neg(temp(3, xt::kXXXX))));
        code.push_back(rcc(4, kW, neg(temp(3, xt::kYYYY))));
        code.push_back(mac_out(xt::kMacMul, kOutD0, temp(4), constant(-95)));
        code.push_back(position_end());
        Case c{"rcc of zeros after infinities", words_of(code), zero_constants(), {}, {0, 255, 255, 0}};
        set(*c.constants, -96, 0.0f, -0.0f, 0.0f, 0.0f);
        all.push_back(std::move(c));
    }

    // RCC of +0 and -0, from a constant and from an input, with and without the source negate:
    //   rcc r1.x, S.x   rcc r1.y, S.y   rcc r1.z, -S.x   rcc r1.w, -S.y   (S = (+0, -0, 0, 0))
    // gives (2^64, -2^64, -2^64, 2^64), times -2^-64 is (-1, 1, 1, -1): bytes (0, 255, 255, 0).
    for (bool from_input : {false, true}) {
        const Src s = from_input ? input(1) : constant(-96);
        std::vector<std::array<uint32_t, 4>> code;
        code.push_back(rcc(1, kX, Src{s.mux, s.index, s.constant, xt::kXXXX, false}));
        code.push_back(rcc(1, kY, Src{s.mux, s.index, s.constant, xt::kYYYY, false}));
        code.push_back(rcc(1, kZ, neg(Src{s.mux, s.index, s.constant, xt::kXXXX, false})));
        code.push_back(rcc(1, kW, neg(Src{s.mux, s.index, s.constant, xt::kYYYY, false})));
        code.push_back(mac_out(xt::kMacMul, kOutD0, temp(1), constant(-95)));
        code.push_back(position_end());
        Case c{std::string("rcc signed zero from ") + (from_input ? "v1" : "c[-96]"), words_of(code), zero_constants(),
               {0.0f, -0.0f, 0.0f, 0.0f}, {0, 255, 255, 0}};
        set(*c.constants, -96, 0.0f, -0.0f, 0.0f, 0.0f);
        all.push_back(std::move(c));
    }

    // The zero-product rule with -0 factors: mul r2, c[-94], r3 with r3 = c[-93]; every lane has a zero factor, so every
    // product is +0 and each RCC gives +2^64: bytes (0, 0, 0, 0). A -0 product would give 255 in its lane.
    {
        std::vector<std::array<uint32_t, 4>> code;
        code.push_back(mac_temp(xt::kMacMov, 3, 15, constant(-93)));
        code.push_back(mac_temp(xt::kMacMul, 2, 15, constant(-94), temp(3)));
        zero_signs_to_colour(code, 2);
        code.push_back(position_end());
        Case c{"mul with -0 factors", words_of(code), zero_constants(), {}, {0, 0, 0, 0}};
        set(*c.constants, -94, -0.0f, 0.0f, -0.0f, 3.0f);
        set(*c.constants, -93, 3.0f, -3.0f, -0.0f, -0.0f);
        all.push_back(std::move(c));
    }
    // The same products as a MAD with a -0 addend: +0 + -0 is +0 (bytes 0); a -0 product would leave -0 (255).
    {
        std::vector<std::array<uint32_t, 4>> code;
        code.push_back(mac_temp(xt::kMacMov, 3, 15, constant(-93)));
        code.push_back(mac_temp(xt::kMacMov, 4, 15, constant(-92)));
        code.push_back(mac_temp(xt::kMacMad, 2, 15, constant(-94), temp(3), temp(4)));
        zero_signs_to_colour(code, 2);
        code.push_back(position_end());
        Case c{"mad with -0 factors and a -0 addend", words_of(code), zero_constants(), {}, {0, 0, 0, 0}};
        set(*c.constants, -94, -0.0f, 0.0f, -0.0f, 3.0f);
        set(*c.constants, -93, 3.0f, -3.0f, -0.0f, -0.0f);
        set(*c.constants, -92, -0.0f, -0.0f, -0.0f, -0.0f);
        all.push_back(std::move(c));
    }
    // Zero times an infinity or a NaN is +0 on the NV2A (strict only: the bindings are not bounded): bytes (0, 0, 0, 0).
    {
        std::vector<std::array<uint32_t, 4>> code;
        code.push_back(mac_temp(xt::kMacMov, 3, 15, constant(-93)));
        code.push_back(mac_temp(xt::kMacMul, 2, 15, constant(-94), temp(3)));
        zero_signs_to_colour(code, 2);
        code.push_back(position_end());
        Case c{"mul of zeros by infinities and NaNs", words_of(code), zero_constants(), {}, {0, 0, 0, 0}};
        set(*c.constants, -94, 0.0f, -0.0f, -inf, nan);
        set(*c.constants, -93, inf, nan, -0.0f, 0.0f);
        all.push_back(std::move(c));
    }
    // DP4 sums left to right: v1 = (1, 1, 1, 1), c[-91] = (2^23, -2^23, 1, 0.25), so ((2^23 - 2^23) + 1) + 0.25 = 1.25,
    // where p0 + (p1 + (p3 + p2)) would round -8388606.75 to -8388607 and give 1. sge oD0, r2.x, (1.125, 2, 0.5, -1):
    // bytes (255, 0, 255, 255); a reassociated sum gives (0, 0, 255, 255).
    {
        std::vector<std::array<uint32_t, 4>> code;
        code.push_back(mac_temp(xt::kMacDp4, 2, kX, input(1), constant(-91)));
        code.push_back(mac_out(kMacSge, kOutD0, temp(2, xt::kXXXX), constant(-90)));
        code.push_back(position_end());
        Case c{"dp4 left to right", words_of(code), zero_constants(), {1, 1, 1, 1}, {255, 0, 255, 255}};
        set(*c.constants, -91, 8388608.0f, -8388608.0f, 1.0f, 0.25f);
        set(*c.constants, -90, 1.125f, 2.0f, 0.5f, -1.0f);
        all.push_back(std::move(c));
    }
    // Relative reads: arl a0.x, v1.x; mov oD0, c[a0.x - 86] (register -86 + a0, so a0 = 0 reads c[-86]). ARL floors;
    // a read outside c[-96..95] is (0, 0, 0, 0). Rows are coloured so that rounding, truncation or a clamp to the edge
    // row would each read another colour.
    {
        struct Read { float a0; Color intended; };
        const Read reads[] = {
            {0.0f, {255, 0, 0, 255}},     // c[-86]
            {5.0f, {0, 255, 0, 255}},     // c[-81]
            {2.75f, {0, 0, 255, 255}},    // floor 2 -> c[-84]; nearest 3 would read c[-83] (white)
            {-0.25f, {255, 255, 0, 255}}, // floor -1 -> c[-87]; truncation 0 would read c[-86] (red)
            {-10.0f, {0, 255, 255, 255}}, // c[-96], the first row
            {181.0f, {255, 0, 255, 255}}, // c[95], the last row
            {-11.0f, {0, 0, 0, 0}},       // c[-97]: outside, zeros (a clamp would read c[-96])
            {-30.0f, {0, 0, 0, 0}},       // c[-116]: outside, zeros
            {182.0f, {0, 0, 0, 0}},       // c[96]: outside, zeros (a clamp would read c[95])
            {200.0f, {0, 0, 0, 0}},       // c[114]: outside, zeros
        };
        std::vector<std::array<uint32_t, 4>> code;
        code.push_back(arl(input(1, xt::kXXXX)));
        code.push_back(mac_out(xt::kMacMov, kOutD0, constant(-86), {}, true));
        code.push_back(position_end());
        const std::vector<uint32_t> words = words_of(code);
        for (const Read& read : reads) {
            Case c{"relative read a0 = " + std::to_string(read.a0), words, zero_constants(), {read.a0, 0, 0, 0},
                   read.intended};
            Constants& k = *c.constants;
            for (auto& row : k) row = {0, 0, 0, 0};
            set(k, -86, 1, 0, 0, 1);
            set(k, -81, 0, 1, 0, 1);
            set(k, -84, 0, 0, 1, 1);
            set(k, -83, 1, 1, 1, 1);
            set(k, -87, 1, 1, 0, 1);
            set(k, -96, 0, 1, 1, 1);
            set(k, 95, 1, 0, 1, 1);
            all.push_back(std::move(c));
        }
    }
    return all;
}

// Draws one case in one lowering. False with `err` when the case cannot run at all (a refused program or frame, or a
// CPU reference that disagrees with the hand-worked bytes); true otherwise, with `mismatch` set when the device's pixel
// differs from the reference.
bool draw_case(SmokeRenderer& backend, const Case& c, bool bounded, unsigned frame_number, std::string& mismatch,
               std::string& err) {
    mismatch.clear();
    xshader::VertexGlslLimits limits;
    // As xd3d8 creates every game program (libs/xd3d8/src/shaders.cpp): the whole 192-row relative constant file, the
    // bounded lowering built beside the strict one, inputs v0 and v1 declared.
    limits.constants = 192;
    limits.relative_constants = true;
    limits.arithmetic = xshader::VertexArithmetic::Bounded;
    limits.declared_inputs = 0x0003;
    std::string reason;
    auto snapshot = VertexProgramSnapshot::create_microcode(c.words.data(), c.words.size(), limits, reason);
    if (!snapshot) { err = "GXM nv2a " + c.name + ": program refused: " + reason; return false; }

    float constants[192][4];
    for (size_t r = 0; r < 192; ++r) for (size_t k = 0; k < 4; ++k) constants[r][k] = (*c.constants)[r][k];
    // Window coordinates past every edge (the tail clips them), depth 0.5 of a depth scale of 1, w 1.
    const float corners[4][2] = {{-64, -64}, {704, -64}, {-64, 544}, {704, 544}};
    float vertices[4][8];
    for (unsigned v = 0; v < 4; ++v) {
        vertices[v][0] = corners[v][0]; vertices[v][1] = corners[v][1]; vertices[v][2] = 0.5f; vertices[v][3] = 1;
        for (unsigned k = 0; k < 4; ++k) vertices[v][4 + k] = c.v1[k];
    }

    // The reference: the CPU interpreter on vertex 0 (every vertex has the same v1, so oD0 is the same everywhere).
    xshader::VertexIn in;
    for (unsigned k = 0; k < 4; ++k) { in.v[0][k] = vertices[0][k]; in.v[1][k] = c.v1[k]; }
    xshader::VertexOut out;
    const char* unsupported = nullptr;
    if (!xshader::run(snapshot->program(), constants, in, out, &unsupported)) {
        err = "GXM nv2a " + c.name + ": the CPU reference refused the program (" +
              (unsupported ? unsupported : "?") + ")";
        return false;
    }
    Color reference{};
    for (unsigned k = 0; k < 4; ++k) {
        if (out.d0[k] != 0.0f && out.d0[k] != 1.0f) {
            err = "GXM nv2a " + c.name + ": the CPU reference's oD0 lane " + std::to_string(k) + " is " +
                  std::to_string(out.d0[k]) + ", not 0 or 1 (fixture bug)";
            return false;
        }
        reference[k] = out.d0[k] == 1.0f ? 255 : 0;
    }
    if (reference != c.intended) {
        err = "GXM nv2a " + c.name + ": xshader::run gives " + std::to_string(reference[0]) + "," +
              std::to_string(reference[1]) + "," + std::to_string(reference[2]) + "," + std::to_string(reference[3]) +
              ", the hand-worked bytes are " + std::to_string(c.intended[0]) + "," + std::to_string(c.intended[1]) +
              "," + std::to_string(c.intended[2]) + "," + std::to_string(c.intended[3]);
        return false;
    }

    FrameList frame;
    frame.begin_frame(60000 + frame_number);
    ClearOp clear;
    clear.color = true;
    clear.rgba[0] = clear.rgba[1] = clear.rgba[2] = 0.25f;   // grey: a draw that never landed shows
    frame.begin_pass({}, clear);
    DrawCall draw;
    draw.program.vertex = VertexMode::Nv2a;
    draw.program.stages[0].color_op = StageOp::SelectArg1;
    draw.program.stages[0].color_arg1 = StageArg::Diffuse;
    draw.program.stages[0].alpha_op = StageOp::SelectArg1;
    draw.program.stages[0].alpha_arg1 = StageArg::Diffuse;
    // The compact NV2A layout (M16-D3, rhi/validate.cpp): attribute i feeds the i-th register the program both declares
    // and reads, so a program that never reads v1 takes v0 alone. vn's four floats sit at byte 16 n of the vertex.
    draw.layout.stride = 32;
    const std::vector<uint8_t>& registers = snapshot->lowered().inputs;
    draw.layout.count = uint8_t(registers.size());
    for (size_t i = 0; i < registers.size(); ++i)
        draw.layout.attributes[i] = {AttribSlot(i), AttribType::Float4, uint16_t(16 * registers[i])};
    draw.vertices = frame.append(vertices, sizeof vertices);
    draw.prim = Prim::TriangleStrip;
    draw.count = 4;
    draw.vertex_data = VertexDrawData::create(snapshot, constants, 640, 480, 1.0f, reason, bounded);
    if (!draw.vertex_data) { err = "GXM nv2a " + c.name + ": draw data refused: " + reason; return false; }
    const bool drew_bounded = draw.vertex_data->lowering().arithmetic == xshader::VertexArithmetic::Bounded;
    if (drew_bounded != bounded) {
        err = "GXM nv2a " + c.name + ": asked for the " + (bounded ? "bounded" : "strict") + " lowering, got the other";
        return false;
    }
    frame.draw(draw);
    frame.end_pass();
    frame.present();
    if (!backend.execute(frame, err)) return false;
    std::memset(frame.arena_bytes({0, uint32_t(frame.arena().size())}), 0xA5, frame.arena().size());
    frame.reset();

    uint8_t actual[4]{};
    if (!backend.read_pixel(320, 240, actual, err)) return false;
    if (!backend.compares()) return true;   // collecting: nothing was drawn (smoke_renderer.h)
    if (std::memcmp(actual, reference.data(), 4) != 0) {
        // A wrong pixel is reported and the family goes on, so one device run shows every case that differs.
        mismatch = "GXM nv2a " + c.name + " (" + (bounded ? "bounded" : "strict") + "): expected " +
                   std::to_string(reference[0]) + "," + std::to_string(reference[1]) + "," +
                   std::to_string(reference[2]) + "," + std::to_string(reference[3]) + " got " +
                   std::to_string(actual[0]) + "," + std::to_string(actual[1]) + "," + std::to_string(actual[2]) +
                   "," + std::to_string(actual[3]);
    }
    return true;
}

bool all_bounded(const Case& c) {
    for (const auto& row : *c.constants) for (float lane : row) if (!xshader::vertex_value_bounded(lane)) return false;
    return true;
}

}  // namespace

bool nv2a_vertex_checks(SmokeRenderer& backend, unsigned& frames, std::string& err) {
    frames = 0;
    unsigned strict = 0, bounded = 0, failed = 0;
    std::string first_mismatch, mismatch;
    for (const Case& c : cases()) {
        for (bool lowering_bounded : {false, true}) {
            // Infinities and NaNs: the strict program only, as xd3d8 would choose.
            if (lowering_bounded && !all_bounded(c)) continue;
            if (!draw_case(backend, c, lowering_bounded, frames++, mismatch, err)) return false;
            ++(lowering_bounded ? bounded : strict);
            if (mismatch.empty()) continue;
            smoke_log("%s\n", mismatch.c_str());
            if (!failed++) first_mismatch = mismatch;
        }
    }
    if (failed) {
        err = std::to_string(failed) + " of " + std::to_string(strict + bounded) + " NV2A cases differ; first: " +
              first_mismatch;
        return false;
    }
    smoke_log("GXM nv2a vertices PASS: %u strict and %u bounded cases exact against xshader::run (RCC signed zeros, "
              "RCP of zeros, colours of infinities, zero products with -0 factors and an addend, zero times infinity "
              "and NaN, DP4 order, relative reads in and out of c[-96..95])\n", strict, bounded);
    return true;
}
