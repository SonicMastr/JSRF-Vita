// Writes NV2A vertex program instructions for the tests of position_program.h, field by field, in the layout
// host/shaders.cpp's RunVertexProgram reads (four words an instruction; the first word is not read).
#pragma once

#include <stdint.h>

#include <initializer_list>
#include <random>
#include <vector>

namespace program_words {

// The multiply-accumulate half's operations and the inverse-logic half's, by their numbers in the instruction.
enum Mac : uint32_t { kMacNone = 0, kMov, kMul, kAdd, kMad, kDp3, kDph, kDp4, kDst, kMin, kMax, kSlt, kSge, kArl };
enum Ilu : uint32_t { kIluNone = 0, kIluMov, kRcp, kRcc, kRsq, kExp, kLog, kLit };

// Where an operand reads from (its two "mux" bits).
enum Source : uint32_t { kZero = 0, kTemp = 1, kInput = 2, kConstant = 3 };

constexpr uint32_t kXyzw = 0x1B;   // the swizzle that changes nothing: lanes 0, 1, 2, 3, two bits each from the top
constexpr uint32_t kAll = 0xF;     // a write mask: x is bit 3, w is bit 0

// The component each lane reads, 0 (x) to 3 (w).
constexpr uint32_t swizzle(uint32_t x, uint32_t y, uint32_t z, uint32_t w) { return x << 6 | y << 4 | z << 2 | w; }

struct Operand {
    Source source = kZero;
    uint32_t temp = 0;   // the temporary register, for kTemp
    uint32_t swizzle = kXyzw;
    bool negate = false;
};

inline Operand input(uint32_t lanes = kXyzw, bool negate = false) { return {kInput, 0, lanes, negate}; }
inline Operand constant(uint32_t lanes = kXyzw, bool negate = false) { return {kConstant, 0, lanes, negate}; }
inline Operand temp(uint32_t index, uint32_t lanes = kXyzw, bool negate = false) {
    return {kTemp, index, lanes, negate};
}

struct Instruction {
    Mac mac = kMacNone;
    Ilu ilu = kIluNone;
    Operand a, b, c;
    uint32_t input = 0;        // the v register every kInput operand reads
    uint32_t constant = 0;     // the c register every kConstant operand reads
    bool relative = false;     // add a0 to that c register's number
    uint32_t temp = 0;         // the temporary the results go to
    uint32_t mac_mask = 0, ilu_mask = 0;
    uint32_t out_mask = 0;     // the lanes written to an output register
    bool to_output = true;     // (the other choice writes a constant, which the CPU run ignores)
    uint32_t out_address = 0;  // 0 is the position
    bool out_from_ilu = false;
    bool end = false;
};

inline void append(std::vector<uint32_t> & words, const Instruction & i) {
    words.push_back(0);
    words.push_back(i.a.swizzle | uint32_t(i.a.negate) << 8 | i.input << 9 | i.constant << 13 | uint32_t(i.mac) << 21 |
                    uint32_t(i.ilu) << 25);
    words.push_back((i.c.temp >> 2) | i.c.swizzle << 2 | uint32_t(i.c.negate) << 10 | uint32_t(i.b.source) << 11 |
                    i.b.temp << 13 | i.b.swizzle << 17 | uint32_t(i.b.negate) << 25 | uint32_t(i.a.source) << 26 |
                    i.a.temp << 28);
    words.push_back(uint32_t(i.end) | uint32_t(i.relative) << 1 | uint32_t(i.out_from_ilu) << 2 | i.out_address << 3 |
                    uint32_t(i.to_output) << 11 | i.out_mask << 12 | i.ilu_mask << 16 | i.temp << 20 |
                    i.mac_mask << 24 | uint32_t(i.c.source) << 28 | (i.c.temp & 3) << 30);
}

inline std::vector<uint32_t> program(std::initializer_list<Instruction> instructions) {
    std::vector<uint32_t> words;
    for (const Instruction & i : instructions) append(words, i);
    return words;
}

// ---- the XDK compiler's screen-space end, which every program of the title has ------------------------------------

// mul r12.xyz, r12, c58 and, beside it in the same instruction, rcc r1.x, r12.w; the multiply half's result goes to the
// position, the other half's to r1.x.
inline Instruction screen_end_scale(uint32_t scale_register = 58) {
    Instruction i;
    i.mac = kMul;
    i.ilu = kRcc;
    i.a = temp(12);
    i.b = constant();
    i.c = temp(12, swizzle(3, 3, 3, 3));
    i.constant = scale_register;
    i.ilu_mask = 8;   // x
    i.out_mask = 0xE;   // xyz
    return i;
}

// mad r12.xyz, r12, r1.x, c59
inline Instruction screen_end_offset(uint32_t offset_register = 59) {
    Instruction i;
    i.mac = kMad;
    i.a = temp(12);
    i.b = temp(1, swizzle(0, 0, 0, 0));
    i.c = constant();
    i.constant = offset_register;
    i.out_mask = 0xE;
    i.end = true;
    return i;
}

inline void append_screen_end(std::vector<uint32_t> & words) {
    append(words, screen_end_scale());
    append(words, screen_end_offset());
}

// ---- programs and registers by chance, for the comparisons of two ways to run one program ------------------------

using Random = std::mt19937;

inline uint32_t below(Random & random, uint32_t count) { return random() % count; }
inline bool one_in(Random & random, uint32_t count) { return below(random, count) == 0; }

inline Operand random_operand(Random & random) {
    Operand o;
    o.source = Source(below(random, 8) == 0 ? 0 : 1 + below(random, 3));
    o.temp = one_in(random, 10) ? below(random, 16) : below(random, 13);   // 13 to 15 read r0
    o.swizzle = one_in(random, 2) ? kXyzw : below(random, 256);
    o.negate = one_in(random, 4);
    return o;
}

// Every field takes every value some of the time; the values that let an instruction reach the position (a write to
// output 0, a full mask, a temporary below 13) come up often enough that most programs leave one.
inline Instruction random_instruction(Random & random) {
    Instruction i;
    i.mac = Mac(one_in(random, 12) ? below(random, 16) : 1 + below(random, 13));
    i.ilu = Ilu(one_in(random, 3) ? below(random, 8) : 0);
    i.a = random_operand(random);
    i.b = random_operand(random);
    i.c = random_operand(random);
    i.input = below(random, 16);
    i.constant = one_in(random, 12) ? below(random, 256) : below(random, 192);
    i.relative = one_in(random, 6);
    i.temp = one_in(random, 10) ? below(random, 16) : below(random, 13);
    i.mac_mask = one_in(random, 2) ? kAll : below(random, 16);
    i.ilu_mask = one_in(random, 2) ? kAll : below(random, 16);
    i.out_mask = one_in(random, 3) ? 0 : one_in(random, 2) ? kAll : below(random, 16);
    i.to_output = !one_in(random, 6);
    i.out_address = one_in(random, 2) ? 0 : below(random, 256);
    i.out_from_ilu = one_in(random, 4);
    i.end = one_in(random, 40);
    return i;
}

inline std::vector<uint32_t> random_program(Random & random) {
    std::vector<uint32_t> words;
    const uint32_t length = 1 + below(random, 24);
    for (uint32_t n = 0; n < length; n++) append(words, random_instruction(random));
    if (one_in(random, 2)) words.back() |= 1;   // the last instruction usually says it is the last
    return words;
}

// Small numbers, with zeros (the reciprocals' special case) and whole numbers (the address register's) among them.
inline float random_value(Random & random) {
    switch (below(random, 8)) {
    case 0: return 0.0f;
    case 1: return float(int(below(random, 9)) - 4);
    default: return (float(below(random, 1 << 16)) / float(1 << 13)) - 4.0f;
    }
}

struct Registers {
    float v[16][4];
    float c[192][4];
};

inline void fill(Random & random, Registers & registers) {
    for (auto & row : registers.v)
        for (float & value : row) value = random_value(random);
    for (auto & row : registers.c)
        for (float & value : row) value = random_value(random);
}

}  // namespace program_words
