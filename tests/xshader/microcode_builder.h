#pragma once
// Builds NV2A vertex-program microcode from field values, for tests (spec M3b §5.1: "decoder field tests on
// hand-encoded words"). Bit positions: docs/superpowers/notes/2026-10-04-m3b-facts.md §3, the table taken from xemu
// hw/xbox/nv2a/pgraph/glsl/vsh-prog.c field_mapping[] ("DWORD BitPos BitSize"). The test "the test microcode builder
// reproduces the XDK fix-up words" checks this encoder against two real XDK instructions, so a decoder test that uses
// it is not just checking the encoder against itself.
#include <array>
#include <cstdint>
#include <initializer_list>
#include <vector>

namespace xshader_test {

// Source swizzle bytes: x in bits 6-7, y 4-5, z 2-3, w 0-1, each 0 = x, 1 = y, 2 = z, 3 = w (facts §3).
constexpr uint32_t kXYZW = 0x1B, kXXXX = 0x00, kYYYY = 0x55, kZZZZ = 0xAA, kWWWW = 0xFF;
// Source register files (a source's 2-bit mux field; 0 selects nothing).
constexpr uint32_t kMuxTemp = 1, kMuxInput = 2, kMuxConstant = 3;
// Opcode numbers (facts §3 table).
constexpr uint32_t kMacMov = 1, kMacMul = 2, kMacAdd = 3, kMacMad = 4, kMacDph = 6, kMacDp4 = 7, kMacArl = 13;
constexpr uint32_t kIluMov = 1, kIluRcc = 3, kIluRsq = 4;
// The 8-bit output address the XDK assembler writes for output register `index` (index + 0xF0; facts §3). The decoder
// reads only the low four bits, so the XDK fix-up's plain 0 means oPos too.
constexpr uint32_t output_address(uint32_t index) { return 0xF0 | index; }
constexpr uint32_t kNoOutput = 0xFF;

// Every field of one instruction. The defaults are an instruction that does nothing: no ops, every source a temp
// (r0.xyzw, mux 1), no writes, no END.
struct Fields {
    uint32_t ilu = 0, mac = 0;
    uint32_t constant = 0;          // the constant field: register + 96 (c[-96..95] -> 0..191)
    uint32_t input = 0;             // v0-v15
    uint32_t a_neg = 0, a_swizzle = kXYZW, a_temp = 0, a_mux = kMuxTemp;
    uint32_t b_neg = 0, b_swizzle = kXYZW, b_temp = 0, b_mux = kMuxTemp;
    uint32_t c_neg = 0, c_swizzle = kXYZW, c_temp = 0, c_mux = kMuxTemp;
    uint32_t mac_mask = 0;          // write masks: x = 8, y = 4, z = 2, w = 1
    uint32_t out_temp = 0;          // OUT_R
    uint32_t ilu_mask = 0, out_mask = 0;
    uint32_t out_is_register = 1;   // ORB: 1 = output register, 0 = constant (vertex state shaders only)
    uint32_t out_address = kNoOutput;
    uint32_t out_from_ilu = 0;      // output mux: 0 = MAC result, 1 = ILU result
    uint32_t relative = 0;          // a0-relative constant read
    uint32_t final = 0;             // END
};

// D0 is unused (always 0). "D1:25-27" in the facts table means dword 1, bits 25-27.
inline std::array<uint32_t, 4> encode(const Fields& f) {
    const uint32_t d1 = f.ilu << 25 | f.mac << 21 | f.constant << 13 | f.input << 9 | f.a_neg << 8 | f.a_swizzle;
    const uint32_t d2 = f.a_temp << 28 | f.a_mux << 26 | f.b_neg << 25 | f.b_swizzle << 17 | f.b_temp << 13 |
                        f.b_mux << 11 | f.c_neg << 10 | f.c_swizzle << 2 | f.c_temp >> 2;   // C temp: high 2 bits here
    const uint32_t d3 = (f.c_temp & 3) << 30 | f.c_mux << 28 | f.mac_mask << 24 | f.out_temp << 20 | f.ilu_mask << 16 |
                        f.out_mask << 12 | f.out_is_register << 11 | f.out_address << 3 | f.out_from_ilu << 2 |
                        f.relative << 1 | f.final;                                          // ... low 2 bits here
    return {0, d1, d2, d3};
}

// A whole program: the header (type 0x2078 "xvs" in the low 16 bits, the instruction count in the high 16; facts §3),
// then the instructions.
inline std::vector<uint32_t> program(std::initializer_list<std::array<uint32_t, 4>> instructions) {
    std::vector<uint32_t> words = {uint32_t(instructions.size()) << 16 | 0x2078};
    for (const std::array<uint32_t, 4>& ins : instructions) words.insert(words.end(), ins.begin(), ins.end());
    return words;
}

// The XDK's viewport fix-up, byte-identical in all 154 of the game's programs (facts §2). XDK code, which D3D's
// shader assembler appends to every program, quoted verbatim in the facts note:
//   mul oPos.xyz, r12, c[-38]  +  rcc r1.x, r12.w
//   mad oPos.xyz, r12, r1.x, c[-37]                    (END)
constexpr std::array<uint32_t, 4> kFixupMul = {0x00000000, 0x0647401B, 0xC4361BFF, 0x1078E800};
constexpr std::array<uint32_t, 4> kFixupMad = {0x00000000, 0x0087601B, 0xC400286C, 0x3070E801};

// A hand-built program with vs144's structure (facts §3 "vs144", survey §3): the title logo's shader re-encoded from
// its description, not copied from the game. 12 instructions:
//   dp4 r0.x/y/z, v0, c11/c12/c13
//   dp4 r0.w, v0, c14  +  mov oFog.x, r0.z      (ILU paired; it reads r0.z before the MAC writes r0.w)
//   mov oD0, c1
//   mov oT0.xy, v2
//   dp4 oPos.x/y/z/w, r0, c7/c8/c9/c10
//   the XDK fix-up (kFixupMul, kFixupMad), which turns clip space into window coordinates (facts §2).
inline std::vector<uint32_t> vs144_like_program() {
    auto dp4_r0 = [](uint32_t constant_register, uint32_t mask) {
        Fields f;
        f.mac = kMacDp4;
        f.constant = constant_register + 96;
        f.a_mux = kMuxInput;     // v0 (input field 0)
        f.b_mux = kMuxConstant;
        f.mac_mask = mask;
        f.out_temp = 0;          // r0
        return f;
    };
    Fields w = dp4_r0(14, 1);
    w.ilu = kIluMov;
    w.c_swizzle = kZZZZ;         // C = r0.zzzz (temp r0, mux 1: the defaults)
    w.out_mask = 8;
    w.out_address = output_address(5);   // oFog
    w.out_from_ilu = 1;
    Fields d0;
    d0.mac = kMacMov;
    d0.constant = 1 + 96;
    d0.a_mux = kMuxConstant;
    d0.out_mask = 0xF;
    d0.out_address = output_address(3);  // oD0
    Fields t0;
    t0.mac = kMacMov;
    t0.input = 2;
    t0.a_mux = kMuxInput;
    t0.out_mask = 0xC;                   // xy
    t0.out_address = output_address(9);  // oT0
    auto dp4_pos = [](uint32_t constant_register, uint32_t mask) {
        Fields f;
        f.mac = kMacDp4;
        f.constant = constant_register + 96;
        f.b_mux = kMuxConstant;          // A = r0 (the defaults)
        f.out_mask = mask;
        f.out_address = output_address(0);   // oPos
        return f;
    };
    return program({encode(dp4_r0(11, 8)), encode(dp4_r0(12, 4)), encode(dp4_r0(13, 2)), encode(w), encode(d0),
                    encode(t0), encode(dp4_pos(7, 8)), encode(dp4_pos(8, 4)), encode(dp4_pos(9, 2)),
                    encode(dp4_pos(10, 1)), kFixupMul, kFixupMad});
}

// The constants the game would set for vs144-like draws, chosen so every step is exact in float32:
//   c1 = the constant colour;
//   c11..c14 = a world-view matrix as dp4 rows: r0 = (x, y, z + 5, 1);
//   c7..c10 = a projection as dp4 rows: clip = (2 r0.x, 2 r0.y, 0.5 r0.z, r0.z).
// c[-38] and c[-37] are not here: xd3d8 writes them from the viewport (Task 10); the interpreter test sets them.
struct ConstantValue {
    int reg;
    float x, y, z, w;
};
inline std::vector<ConstantValue> vs144_like_constants() {
    return {{1, 0.5f, 0.25f, 1.0f, 0.75f},
            {7, 2, 0, 0, 0},  {8, 0, 2, 0, 0},  {9, 0, 0, 0.5f, 0}, {10, 0, 0, 1, 0},
            {11, 1, 0, 0, 0}, {12, 0, 1, 0, 0}, {13, 0, 0, 1, 5},   {14, 0, 0, 0, 1}};
}

}  // namespace xshader_test
