// position_program.h: a vertex program cut down to what its position needs. The values are worked by hand from the
// operations as host/shaders.cpp's RunVertexProgram runs them; reference/compare_with_jet2.cpp runs that function
// itself beside this one, from the user's clone.
#include "doctest.h"

#include <math.h>
#include <string.h>

#include <vector>

#include "position_program.h"
#include "program_words.h"

using namespace jet2::device;
using namespace program_words;

namespace {

// v[i] = (i + 1, i + 1.25, i + 1.5, i + 1.75); c[i] = (i / 2, i / 2 - 1, i / 2 - 2, i / 2 - 3): every product and
// sum below is exact in a float.
Registers counted() {
    Registers registers;
    for (int i = 0; i < 16; i++)
        for (int lane = 0; lane < 4; lane++) registers.v[i][lane] = float(i + 1) + 0.25f * float(lane);
    for (int i = 0; i < 192; i++)
        for (int lane = 0; lane < 4; lane++) registers.c[i][lane] = float(i) * 0.5f - float(lane);
    return registers;
}

struct Position {
    float x, y, z, w;
};

Position run(const std::vector<uint32_t> & words, const Registers & registers,
             PositionProgram::Keep keep = PositionProgram::Keep::kPosition, uint32_t * steps = nullptr) {
    PositionProgram program;
    program.build(words.data(), uint32_t(words.size() / 4), keep);
    if (steps) *steps = program.steps();
    float pos[4];
    program.run(registers.v, registers.c, pos);
    return {pos[0], pos[1], pos[2], pos[3]};
}

uint32_t steps_of(const std::vector<uint32_t> & words, PositionProgram::Keep keep = PositionProgram::Keep::kPosition) {
    uint32_t steps = 0;
    run(words, counted(), keep, &steps);
    return steps;
}

// The multiply half's result to the lanes `mask` of the position.
Instruction to_position(Mac mac, Operand a, Operand b, Operand c, uint32_t mask = kAll) {
    Instruction i;
    i.mac = mac;
    i.a = a;
    i.b = b;
    i.c = c;
    i.out_mask = mask;
    return i;
}

// The multiply half's result to the lanes `mask` of temporary `temp`.
Instruction to_temp(Mac mac, Operand a, Operand b, Operand c, uint32_t temp, uint32_t mask = kAll) {
    Instruction i;
    i.mac = mac;
    i.a = a;
    i.b = b;
    i.c = c;
    i.temp = temp;
    i.mac_mask = mask;
    return i;
}

// The other half's result, of operand c, straight to the position.
Instruction ilu_to_position(Ilu ilu, Operand c) {
    Instruction i;
    i.ilu = ilu;
    i.c = c;
    i.out_mask = kAll;
    i.out_from_ilu = true;
    return i;
}

Instruction reading(Instruction i, uint32_t input, uint32_t constant) {
    i.input = input;
    i.constant = constant;
    return i;
}

Instruction to_colour(Instruction i) {   // output 3 instead of the position
    i.out_address = 3;
    return i;
}

Instruction last(Instruction i) {
    i.end = true;
    return i;
}

bool same(float a, float b) { return (isnan(a) && isnan(b)) || memcmp(&a, &b, sizeof a) == 0; }

}  // namespace

TEST_CASE("position program: four dot products with a matrix's rows, and what is not the position is left out") {
    const std::vector<uint32_t> words = program({
        reading(to_position(kDp4, input(), constant(), {}, 8), 0, 96),
        reading(to_colour(to_position(kMov, input(), {}, {})), 3, 0),             // the colour
        reading(to_position(kDp4, input(), constant(), {}, 4), 0, 97),
        reading(to_temp(kMul, input(), constant(), {}, 1), 1, 100),               // lighting, never the position's
        reading(to_position(kDp4, input(), constant(), {}, 2), 0, 98),
        reading(last(to_position(kDp4, input(), constant(), {}, 1)), 0, 99),
    });
    // v0 = (1, 1.25, 1.5, 1.75); c96 = (48, 47, 46, 45), each row after it half more
    // x = 1*48 + 1.25*47 + 1.5*46 + 1.75*45 = 48 + 58.75 + 69 + 78.75
    const Position position = run(words, counted());
    CHECK(position.x == 254.5f);
    CHECK(position.y == 257.25f);   // every lane of the row is 0.5 more: 0.5 * (1 + 1.25 + 1.5 + 1.75) = 2.75
    CHECK(position.z == 260.0f);
    CHECK(position.w == 262.75f);
    CHECK(steps_of(words) == 4);
    // everything: also the lighting's temporary; the colour is no register of the CPU run
    CHECK(steps_of(words, PositionProgram::Keep::kEverything) == 5);
}

TEST_CASE("position program: the temporaries the position is made from are kept, others not") {
    const std::vector<uint32_t> words = program({
        reading(to_temp(kMul, input(), constant(), {}, 0), 0, 4),      // r0 = v0 * c4
        reading(to_temp(kMov, input(), {}, {}, 2), 5, 0),              // r2 = v5: read by nothing below
        reading(to_temp(kAdd, temp(0), {}, constant(), 1), 0, 6),      // r1 = r0 + c6
        to_position(kMov, temp(1), {}, {}),
    });
    // v0 * c4 = (1*2, 1.25*1, 1.5*0, 1.75*-1) = (2, 1.25, 0, -1.75); + c6 (3, 2, 1, 0)
    const Position position = run(words, counted());
    CHECK(position.x == 5.0f);
    CHECK(position.y == 3.25f);
    CHECK(position.z == 1.0f);
    CHECK(position.w == -1.75f);
    CHECK(steps_of(words) == 3);
}

TEST_CASE("position program: a temporary written whole again needs nothing from before; written in part, it does") {
    auto words_with = [](uint32_t mask) {
        return program({
            reading(to_temp(kMul, input(), constant(), {}, 0), 1, 5),      // r0 = v1 * c5, for the colour
            to_colour(to_position(kMov, temp(0), {}, {})),
            reading(to_temp(kMov, input(), {}, {}, 0, mask), 0, 0),        // r0 = v0, in the lanes of mask
            to_position(kMov, temp(0), {}, {}),
        });
    };
    const Position whole = run(words_with(kAll), counted());
    CHECK(whole.x == 1.0f);
    CHECK(whole.w == 1.75f);
    CHECK(steps_of(words_with(kAll)) == 2);

    // without w, the position's w is still v1.w * c5.w = 2.75 * -0.5
    const Position part = run(words_with(0xE), counted());
    CHECK(part.x == 1.0f);
    CHECK(part.z == 1.5f);
    CHECK(part.w == -1.375f);
    CHECK(steps_of(words_with(0xE)) == 3);
}

TEST_CASE("position program: each operation of the multiply half") {
    // A = v2 = (3, 3.25, 3.5, 3.75); B = c7 = (3.5, 2.5, 1.5, 0.5); C = c7.wzyx = (0.5, 1.5, 2.5, 3.5)
    auto result = [](Mac mac) {
        return run(program({reading(to_position(mac, input(), constant(), constant(swizzle(3, 2, 1, 0))), 2, 7)}),
                   counted());
    };
    const float dot3 = 23.875f;   // 3*3.5 + 3.25*2.5 + 3.5*1.5 = 10.5 + 8.125 + 5.25
    struct Expected {
        Mac mac;
        float x, y, z, w;
    };
    const Expected expected[] = {
        {kMov, 3.0f, 3.25f, 3.5f, 3.75f},
        {kMul, 10.5f, 8.125f, 5.25f, 1.875f},
        {kAdd, 3.5f, 4.75f, 6.0f, 7.25f},
        {kMad, 11.0f, 9.625f, 7.75f, 5.375f},
        {kDp3, dot3, dot3, dot3, dot3},
        {kDph, dot3 + 0.5f, dot3 + 0.5f, dot3 + 0.5f, dot3 + 0.5f},
        {kDp4, dot3 + 1.875f, dot3 + 1.875f, dot3 + 1.875f, dot3 + 1.875f},
        {kDst, 1.0f, 8.125f, 3.5f, 0.5f},
        {kMin, 3.0f, 2.5f, 1.5f, 0.5f},
        {kMax, 3.5f, 3.25f, 3.5f, 3.75f},
        {kSlt, 1.0f, 0.0f, 0.0f, 0.0f},
        {kSge, 0.0f, 1.0f, 1.0f, 1.0f},
    };
    for (const Expected & e : expected) {
        CAPTURE(e.mac);
        const Position position = result(e.mac);
        CHECK(position.x == e.x);
        CHECK(position.y == e.y);
        CHECK(position.z == e.z);
        CHECK(position.w == e.w);
    }
}

TEST_CASE("position program: operations 0, 13, 14 and 15 of the multiply half write nothing") {
    for (uint32_t mac : {0u, 13u, 14u, 15u}) {
        CAPTURE(mac);
        const std::vector<uint32_t> words = program({
            reading(to_position(kMov, input(), {}, {}), 4, 0),
            reading(to_position(Mac(mac), input(), {}, {}), 9, 0),
        });
        CHECK(run(words, counted()).x == 5.0f);   // v4.x, not v9's
        CHECK(steps_of(words) == 1);
    }
}

TEST_CASE("position program: each operation of the other half") {
    Registers registers = counted();
    const float values[4] = {4.0f, 0.0f, -4.0f, 2.5f};
    memcpy(registers.v[5], values, sizeof values);
    auto result = [&](Ilu ilu, uint32_t lane, bool negate = false) {
        return run(program({reading(ilu_to_position(ilu, input(swizzle(lane, lane, lane, lane), negate)), 5, 0)}),
                   registers);
    };
    CHECK(result(kIluMov, 0).x == 4.0f);
    CHECK(result(kIluMov, 3, true).w == -2.5f);

    for (Ilu reciprocal : {kRcp, kRcc}) {
        CHECK(result(reciprocal, 0).x == 0.25f);
        CHECK(result(reciprocal, 0).w == 0.25f);
        CHECK(result(reciprocal, 2).y == -0.25f);
        CHECK(result(reciprocal, 1).z == 1e38f);   // of zero
    }
    CHECK(result(kRsq, 0).x == 0.5f);
    CHECK(result(kRsq, 2).y == 0.5f);              // of the absolute value
    CHECK(result(kRsq, 1).w == 1e38f);

    const Position exponent = result(kExp, 3);     // of 2.5
    CHECK(exponent.x == 4.0f);
    CHECK(exponent.y == 0.5f);
    CHECK(exponent.z == exp2f(2.5f));
    CHECK(exponent.w == 1.0f);

    const Position logarithm = result(kLog, 2);    // of |-4|
    CHECK(logarithm.x == 2.0f);
    CHECK(logarithm.y == 1.0f);
    CHECK(logarithm.z == 2.0f);
    CHECK(logarithm.w == 1.0f);
    const Position of_zero = result(kLog, 1);
    CHECK(of_zero.x == -1e38f);
    CHECK(of_zero.y == 1.0f);
    CHECK(of_zero.z == -1e38f);
    CHECK(of_zero.w == 1.0f);
}

TEST_CASE("position program: the lighting operation of the other half") {
    Registers registers = counted();
    auto lit = [&](float diffuse, float specular, float power) {
        const float values[4] = {diffuse, specular, 0.0f, power};
        memcpy(registers.v[5], values, sizeof values);
        return run(program({reading(ilu_to_position(kLit, input()), 5, 0)}), registers);
    };
    const Position lit_both = lit(2.0f, 3.0f, 2.0f);
    CHECK(lit_both.x == 1.0f);
    CHECK(lit_both.y == 2.0f);
    CHECK(lit_both.z == 9.0f);
    CHECK(lit_both.w == 1.0f);
    CHECK(lit(-1.0f, 3.0f, 2.0f).y == 0.0f);
    CHECK(lit(-1.0f, 3.0f, 2.0f).z == 0.0f);
    CHECK(lit(2.0f, 0.0f, 2.0f).z == 0.0f);
    CHECK(lit(2.0f, 1.5f, 500.0f).z == powf(1.5f, 127.9961f));     // the power is held to +-127.9961
    CHECK(lit(2.0f, 1.5f, -500.0f).z == powf(1.5f, -127.9961f));
}

TEST_CASE("position program: the other half's result goes to r1 beside a multiply, else to the instruction's temporary") {
    // with a multiply operation in the instruction: r1, whatever the temporary named
    Instruction both = reading(to_temp(kMov, input(), {}, input(swizzle(3, 3, 3, 3)), 5), 0, 0);
    both.ilu = kIluMov;
    both.ilu_mask = kAll;
    const std::vector<uint32_t> beside = program({both, to_position(kMov, temp(1), {}, {})});
    CHECK(run(beside, counted()).x == 1.75f);   // v0.w
    CHECK(steps_of(beside) == 2);

    // alone: the temporary named
    Instruction alone;
    alone.ilu = kRcp;
    alone.c = input(swizzle(0, 0, 0, 0));
    alone.input = 3;   // v3.x = 4
    alone.temp = 5;
    alone.ilu_mask = kAll;
    CHECK(run(program({alone, to_position(kMov, temp(5), {}, {})}), counted()).z == 0.25f);

    // alone with a temporary past r12 named: r0
    alone.temp = 14;
    CHECK(run(program({alone, to_position(kMov, temp(0), {}, {})}), counted()).z == 0.25f);
}

TEST_CASE("position program: an output from the other half needs an operation there") {
    Instruction none = ilu_to_position(kIluNone, input());   // says "from the other half", which does nothing
    none.mac = kMov;
    none.a = input();
    const std::vector<uint32_t> words = program({reading(to_position(kMov, input(), {}, {}), 7, 0), reading(none, 2, 0)});
    CHECK(run(words, counted()).x == 8.0f);   // v7 stays
    CHECK(steps_of(words) == 1);
}

TEST_CASE("position program: operands are swizzled and negated, and a temporary past r12 reads r0") {
    const std::vector<uint32_t> swizzled =
        program({reading(to_position(kMov, input(swizzle(3, 2, 1, 0), true), {}, {}), 0, 0)});
    const Position position = run(swizzled, counted());
    CHECK(position.x == -1.75f);
    CHECK(position.y == -1.5f);
    CHECK(position.z == -1.25f);
    CHECK(position.w == -1.0f);

    const std::vector<uint32_t> past = program({
        reading(to_temp(kMov, input(), {}, {}, 0), 6, 0),
        to_position(kMov, temp(15), {}, {}),
    });
    CHECK(run(past, counted()).x == 7.0f);
    CHECK(steps_of(past) == 2);

    // an operand that reads nothing is zero, and negated it is minus zero
    const Position nothing = run(program({to_position(kMov, Operand{kZero, 0, kXyzw, true}, {}, {})}), counted());
    CHECK(nothing.x == 0.0f);
    CHECK(signbit(nothing.x));
}

TEST_CASE("position program: a constant read through the address register") {
    auto words_with = [](bool relative) {
        Instruction load = reading(to_temp(kArl, input(), {}, {}, 0, 0), 1, 0);   // a0 = floor(v1.x + 0.001)
        Instruction read = reading(to_position(kMov, constant(), {}, {}), 0, 10);
        read.relative = relative;
        return program({load, read});
    };
    Registers registers = counted();
    registers.v[1][0] = 2.0f;
    CHECK(run(words_with(true), registers).x == 6.0f);    // c12.x
    CHECK(steps_of(words_with(true)) == 2);
    registers.v[1][0] = 1.9995f;                          // the 0.001 carries it to 2
    CHECK(run(words_with(true), registers).x == 6.0f);
    registers.v[1][0] = -3.5f;                            // floor(-3.499) = -4
    CHECK(run(words_with(true), registers).x == 3.0f);    // c6.x
    registers.v[1][0] = 500.0f;                           // past c191: zero
    CHECK(run(words_with(true), registers).x == 0.0f);
    registers.v[1][0] = -11.0f;                           // before c0: zero
    CHECK(run(words_with(true), registers).x == 0.0f);

    // nothing reads through it: the load is left out
    CHECK(run(words_with(false), registers).x == 5.0f);   // c10.x
    CHECK(steps_of(words_with(false)) == 1);
}

TEST_CASE("position program: a constant past c191 is zero, and the first instruction marked last ends the program") {
    CHECK(run(program({reading(to_position(kMov, constant(), {}, {}), 0, 200)}), counted()).y == 0.0f);

    const std::vector<uint32_t> ended = program({
        reading(last(to_position(kMov, input(), {}, {})), 2, 0),
        reading(to_position(kMov, input(), {}, {}), 9, 0),
    });
    CHECK(run(ended, counted()).x == 3.0f);
    CHECK(steps_of(ended, PositionProgram::Keep::kEverything) == 1);
}

TEST_CASE("position program: r12 is the position, as a temporary too, and the writes of one instruction keep their order") {
    // r12 written as a temporary, then read as one
    const std::vector<uint32_t> as_temporary = program({
        reading(to_temp(kMov, input(), {}, {}, 12), 3, 0),
        to_temp(kAdd, temp(12), {}, temp(12), 12, 8),   // x = x + x
    });
    const Position doubled = run(as_temporary, counted());
    CHECK(doubled.x == 8.0f);
    CHECK(doubled.y == 4.25f);

    // one instruction writes r12 as its temporary (the multiply half's v3) and as the output (the other half's c20,
    // in y): the output's lanes are written last
    Instruction twice = reading(to_temp(kMov, input(), {}, constant(), 12), 3, 20);
    twice.ilu = kIluMov;
    twice.out_mask = 4;
    twice.out_from_ilu = true;
    const Position both = run(program({twice}), counted());
    CHECK(both.x == 4.0f);
    CHECK(both.y == 9.0f);
    CHECK(both.z == 4.5f);
}

TEST_CASE("position program: no instructions, or none that reaches the position, leave zero") {
    PositionProgram empty;
    float pos[4] = {1, 1, 1, 1};
    const Registers registers = counted();
    empty.run(registers.v, registers.c, pos);
    CHECK(pos[0] == 0.0f);
    CHECK(pos[3] == 0.0f);

    const std::vector<uint32_t> colour_only = program({to_colour(to_position(kMov, input(), {}, {}))});
    CHECK(run(colour_only, counted()).w == 0.0f);
    CHECK(steps_of(colour_only) == 0);

    // built again, a program forgets the one before
    PositionProgram program_;
    const std::vector<uint32_t> first = program({reading(to_position(kMov, input(), {}, {}), 2, 0)});
    program_.build(first.data(), 1);
    program_.build(colour_only.data(), 1);
    program_.run(registers.v, registers.c, pos);
    CHECK(pos[0] == 0.0f);
}

TEST_CASE("position program: cut down, a program leaves the position the whole program leaves") {
    Random random(20261223);
    uint32_t kept = 0, whole = 0, with_position = 0;
    for (int n = 0; n < 4000; n++) {
        const std::vector<uint32_t> words = random_program(random);
        PositionProgram cut, everything;
        cut.build(words.data(), uint32_t(words.size() / 4));
        everything.build(words.data(), uint32_t(words.size() / 4), PositionProgram::Keep::kEverything);
        REQUIRE(cut.steps() <= everything.steps());
        kept += cut.steps();
        whole += everything.steps();
        with_position += cut.steps() != 0;
        for (int vertex = 0; vertex < 3; vertex++) {
            Registers registers;
            fill(random, registers);
            float a[4], b[4];
            cut.run(registers.v, registers.c, a);
            everything.run(registers.v, registers.c, b);
            for (int lane = 0; lane < 4; lane++) {
                CAPTURE(n);
                CAPTURE(lane);
                REQUIRE(same(a[lane], b[lane]));
            }
        }
    }
    // the programs by chance do reach the position, and the cut does leave instructions out
    CHECK(with_position > 2000);
    CHECK(kept * 2 < whole);
}
