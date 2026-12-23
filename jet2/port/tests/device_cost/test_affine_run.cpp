// affine_run.h: the position part of a vertex program as rows of five numbers. The rows are compared with
// PositionProgram::run (which reference/compare_with_jet2.cpp holds to Jet2's own interpreter) on programs made by
// chance, and every operation of the two halves is taken once on numbers and once on the position.
#include "doctest.h"

#include <math.h>
#include <string.h>

#include <vector>

#include "affine_run.h"
#include "position_program.h"
#include "program_words.h"

using namespace jet2::device;
using namespace program_words;

namespace {

constexpr float kRounding = 1.0f / 262144;   // 2^-18, as view_cull.cpp takes it

Instruction to_temp(Mac mac, Operand a, Operand b, Operand c, uint32_t temp_index, uint32_t mask = kAll) {
    Instruction i;
    i.mac = mac;
    i.a = a;
    i.b = b;
    i.c = c;
    i.temp = temp_index;
    i.mac_mask = mask;
    return i;
}

// DP4(a, constant register `index`) to one lane of r12.
Instruction dp4_to_position(Operand a, uint32_t index, uint32_t lane) {
    Instruction i = to_temp(kDp4, a, constant(), {}, 12, 8u >> lane);
    i.constant = index;
    return i;
}

// r12 = the four rows c[first]..c[first+3] times a, then the screen-space end: the usual program of the title.
std::vector<uint32_t> transform_program(Operand a, uint32_t first) {
    std::vector<uint32_t> words;
    for (uint32_t lane = 0; lane < 4; lane++) append(words, dp4_to_position(a, first + lane, lane));
    append_screen_end(words);
    return words;
}

// `body`, then r12 = r0 (all lanes), then the end.
std::vector<uint32_t> with_end(std::vector<Instruction> body) {
    body.push_back(to_temp(kMov, temp(0), {}, {}, 12));
    std::vector<uint32_t> words;
    for (const Instruction & i : body) append(words, i);
    append_screen_end(words);
    return words;
}

PositionProgram built(const std::vector<uint32_t> & words) {
    PositionProgram program;
    program.build(words.data(), uint32_t(words.size() / 4));
    return program;
}

struct Constants {
    float c[192][4] = {};
    float row58[4] = { 320, -240, 1, 0 }, row59[4] = { 320, 240, 0, 0 };
    float v[16][4] = {};
    float flat[64] = {};   // v as a draw of all sixteen attributes holds it

    Constants() {
        for (int i = 0; i < 192; i++)
            for (int lane = 0; lane < 4; lane++) c[i][lane] = float((i * 7 + lane * 3) % 11) / 4 - 1;
        for (int i = 0; i < 16; i++)
            for (int lane = 0; lane < 4; lane++) v[i][lane] = float(i + lane + 1) / 8;
        put_rows();
    }
    // run() reads c58 and c59 from the table itself
    void put_rows() {
        memcpy(c[58], row58, 16);
        memcpy(c[59], row59, 16);
    }
    // Every register an attribute, `known_of_others` the lanes that are the same, but none of the position's.
    AffineInputs inputs(uint8_t known_of_others = 15, int position = 0) {
        AffineInputs in;
        in.position = position;
        in.attributes = 0xFFFF;
        for (int i = 0; i < 16; i++)
            if (i != position) in.same |= uint64_t(known_of_others) << (4 * i);
        memcpy(flat, v, sizeof flat);
        in.attribute_values = flat;
        return in;
    }
    AffineResult affine(const std::vector<uint32_t> & words, const AffineInputs & in) const {
        return affine_run(built(words), in, c, row58, row59);
    }
};

float apply(const AffineLane & lane, const float v[4]) {
    return lane.k[0] * v[0] + lane.k[1] * v[1] + lane.k[2] * v[2] + lane.k[3] * v[3] + lane.k[4];
}

float magnitude(const AffineLane & lane, const float v[4]) {
    return lane.m[0] * fabsf(v[0]) + lane.m[1] * fabsf(v[1]) + lane.m[2] * fabsf(v[2]) + lane.m[3] * fabsf(v[3]) +
           lane.m[4];
}

void check_close(const AffineLane & lane, const float v[4], float expected) {
    const float bound = kRounding * magnitude(lane, v) + 1e-5f;
    CHECK(fabsf(apply(lane, v) - expected) <= bound);
}

// ---- programs that stay affine, made by chance ------------------------------------------------------------------

// A constant register the program may read: not c58 or c59.
uint32_t some_register(Random & random) { return below(random, 2) ? below(random, 58) : 60 + below(random, 36); }

// An operand that may be anything: a temporary, the position input, the uniform input v1, or a constant.
Operand varying_operand(Random & random) {
    Operand o;
    switch (below(random, 4)) {
    case 0: o = temp(below(random, 13)); break;
    case 1: o = input(); break;
    case 2: o = constant(); break;
    default: o = temp(below(random, 3)); break;
    }
    o.swizzle = one_in(random, 2) ? kXyzw : below(random, 256);
    o.negate = one_in(random, 4);
    return o;
}

// An operand that is a number: a constant (perhaps through a0, loaded from a number by the program's first step).
Operand number_operand(Random & random, bool through_a0, Instruction & i) {
    Operand o = constant(one_in(random, 2) ? kXyzw : below(random, 256), one_in(random, 4));
    i.constant = some_register(random);
    i.relative = through_a0 && one_in(random, 3);
    if (i.relative) i.constant = 100 + below(random, 20);   // a0 is 0..3: in range of what is not c58 or c59
    return o;
}

std::vector<uint32_t> affine_program(Random & random) {
    std::vector<uint32_t> words;
    const bool through_a0 = one_in(random, 3);
    if (through_a0) {
        Instruction load;
        load.mac = kArl;
        load.a = constant(swizzle(0, 0, 0, 0));
        load.constant = 7;   // c7.x: set to a small whole number below
        append(words, load);
    }
    const uint32_t length = 4 + below(random, 10);
    for (uint32_t n = 0; n < length; n++) {
        Instruction i;
        const Mac macs[] = { kMov, kMul, kAdd, kMad, kDp3, kDph, kDp4 };
        i.mac = macs[below(random, 7)];
        i.a = varying_operand(random);
        i.c = varying_operand(random);
        i.input = one_in(random, 3) ? 1 : 0;
        if (i.mac == kAdd || i.mac == kMov) {
            i.b = {};
        } else {
            i.b = number_operand(random, through_a0, i);
            // the c register of all three operands is one: a constant A or C reads the same register as B
        }
        i.temp = one_in(random, 4) ? 12 : below(random, 12);
        i.mac_mask = one_in(random, 2) ? kAll : 1 + below(random, 15);
        i.out_mask = one_in(random, 6) ? 1 + below(random, 15) : 0;   // some writes go to the position output
        append(words, i);
    }
    for (uint32_t lane = 0; lane < 4; lane++) {
        Instruction i = dp4_to_position(temp(below(random, 3)), some_register(random), lane);
        append(words, i);
    }
    return words;
}

Registers random_registers(Random & random) {
    Registers registers;
    fill(random, registers);
    registers.c[7][0] = float(below(random, 4));
    return registers;
}

}  // namespace

TEST_CASE("the rows of an affine program give what the program's run gives, before the end and after it") {
    Random random(20261223);
    uint32_t compared = 0, screens = 0;
    for (int trial = 0; trial < 3000; trial++) {
        CAPTURE(trial);
        const std::vector<uint32_t> prefix = affine_program(random);
        std::vector<uint32_t> words = prefix;
        append_screen_end(words);
        Constants set;
        const Registers registers = random_registers(random);
        memcpy(set.c, registers.c, sizeof set.c);
        set.put_rows();
        memcpy(set.v, registers.v, sizeof set.v);
        const AffineResult rows = set.affine(words, set.inputs());
        REQUIRE(rows.failure == AffineFailure::kNone);
        for (int corner = 0; corner < 4; corner++) {
            float v[16][4];
            memcpy(v, set.v, sizeof v);
            for (int lane = 0; lane < 4; lane++) v[0][lane] = random_value(random);
            float before[4], after[4];
            built(prefix).run(v, set.c, before);
            built(words).run(v, set.c, after);
            if (!isfinite(before[0]) || !isfinite(before[1]) || !isfinite(before[3]) || fabsf(before[3]) > 1e18f ||
                !isfinite(magnitude(rows.x, v[0]) + magnitude(rows.y, v[0]) + magnitude(rows.w, v[0])))
                continue;
            compared++;
            check_close(rows.x, v[0], before[0]);
            check_close(rows.y, v[0], before[1]);
            check_close(rows.w, v[0], before[3]);
            const float w = apply(rows.w, v[0]);
            if (fabsf(w) < 0.5f || fabsf(before[3]) < 0.5f) continue;
            screens++;
            // the end: x*c58.x*rcc(w) + c59.x, the same for y
            const float sx = apply(rows.x, v[0]) * set.row58[0] / w + set.row59[0];
            const float sy = apply(rows.y, v[0]) * set.row58[1] / w + set.row59[1];
            const float room_x = 2 * kRounding * magnitude(rows.x, v[0]) * fabsf(set.row58[0] / w) +
                                 1e-3f * fabsf(sx) + 1e-3f;
            const float room_y = 2 * kRounding * magnitude(rows.y, v[0]) * fabsf(set.row58[1] / w) +
                                 1e-3f * fabsf(sy) + 1e-3f;
            CHECK(fabsf(sx - after[0]) <= room_x);
            CHECK(fabsf(sy - after[1]) <= room_y);
        }
    }
    // the trials are not all the trivial ones
    CHECK(compared > 8000);
    CHECK(screens > 3000);
}

TEST_CASE("the usual program, four rows of constants, is read off as the matrix itself") {
    Constants set;
    const AffineResult rows = set.affine(transform_program(input(), 10), set.inputs());
    REQUIRE(rows.failure == AffineFailure::kNone);
    for (int j = 0; j < 4; j++) {
        CHECK(rows.x.k[j] == set.c[10][j]);
        CHECK(rows.y.k[j] == set.c[11][j]);
        CHECK(rows.w.k[j] == set.c[13][j]);
    }
    CHECK(rows.x.k[4] == 0);
}

TEST_CASE("an input that is the same at every vertex is a number, one that changes is another input") {
    Constants set;
    Instruction uses_v1 = to_temp(kMul, constant(), input(), {}, 0);   // r0 = c0 * v1
    uses_v1.input = 1;
    std::vector<uint32_t> words = with_end({ uses_v1 });
    CHECK(set.affine(words, set.inputs(15)).failure == AffineFailure::kNone);
    CHECK(set.affine(words, set.inputs(0)).failure == AffineFailure::kOtherInput);
    // lane by lane: only x of v1 is the same
    uses_v1.b = input(swizzle(0, 0, 0, 0));
    words = with_end({ uses_v1 });
    CHECK(set.affine(words, set.inputs(1)).failure == AffineFailure::kNone);
    uses_v1.b = input(swizzle(1, 1, 1, 1));
    words = with_end({ uses_v1 });
    CHECK(set.affine(words, set.inputs(1)).failure == AffineFailure::kOtherInput);
    // the position itself, read from another register than the one the run was told, is another input
    CHECK(set.affine(transform_program(input(), 10), set.inputs(0, 2)).failure == AffineFailure::kOtherInput);
}

TEST_CASE("a product of two positions, and every operation that is not linear, is unknown") {
    Constants set;
    const AffineInputs in = set.inputs();
    CHECK(set.affine(with_end({ to_temp(kMul, input(), input(), {}, 0) }), in).failure ==
          AffineFailure::kUnknownLane);
    for (Mac mac : { kMin, kMax, kSlt, kSge }) {
        CAPTURE(int(mac));
        CHECK(set.affine(with_end({ to_temp(mac, input(), constant(), {}, 0) }), in).failure ==
              AffineFailure::kUnknownLane);
    }
    for (Ilu ilu : { kRcp, kRcc, kRsq, kExp, kLog, kLit }) {
        CAPTURE(int(ilu));
        Instruction i;
        i.ilu = ilu;
        i.c = input();
        i.temp = 0;
        i.ilu_mask = kAll;
        CHECK(set.affine(with_end({ i }), in).failure == AffineFailure::kUnknownLane);
    }
}

TEST_CASE("unknown spreads, and is replaced only by a write of the lane") {
    Constants set;
    const AffineInputs in = set.inputs();
    const Instruction spoil = to_temp(kMul, input(), input(), {}, 0);
    CHECK(set.affine(with_end({ spoil, to_temp(kAdd, temp(0), {}, constant(), 0) }), in).failure ==
          AffineFailure::kUnknownLane);
    CHECK(set.affine(with_end({ spoil, to_temp(kMov, constant(), {}, {}, 0) }), in).failure == AffineFailure::kNone);
    // only r0's z lane is used by nothing that matters: the position is r0 with z rewritten
    CHECK(set.affine(with_end({ spoil, to_temp(kMov, constant(), {}, {}, 0, 0xD) }), in).failure ==
          AffineFailure::kNone);
}

TEST_CASE("an address loaded from the position, or from an input that changes, makes relative reads unknown") {
    Constants set;
    Instruction load;
    load.mac = kArl;
    load.a = input(swizzle(0, 0, 0, 0));
    Instruction read = to_temp(kMov, constant(), {}, {}, 0);
    read.constant = 40;
    read.relative = true;
    CHECK(set.affine(with_end({ load, read }), set.inputs()).failure == AffineFailure::kUnknownLane);
    load.input = 3;
    CHECK(set.affine(with_end({ load, read }), set.inputs(0)).failure == AffineFailure::kOtherInput);
    // from a number, a0 is known and the read is the register it names, as the CPU run does
    set.v[3][0] = 2.0f;
    const std::vector<uint32_t> words = with_end({ load, read });
    const AffineResult rows = set.affine(words, set.inputs(15));
    REQUIRE(rows.failure == AffineFailure::kNone);
    CHECK(rows.x.k[4] == set.c[42][0]);
    // past the registers it reads zero
    set.v[3][0] = 500.0f;
    CHECK(set.affine(words, set.inputs(15)).x.k[4] == 0);
}

TEST_CASE("a number is made exactly as the CPU run makes it, for every operation") {
    Constants set;
    set.c[1][0] = 0.3f;
    set.c[1][1] = 1.7f;
    set.c[1][2] = -2.9f;
    set.c[1][3] = 5.1f;
    set.c[2][0] = 0.7f;
    set.c[2][1] = -0.3f;
    set.c[2][2] = 3.3f;
    set.c[2][3] = 0.1f;
    std::vector<Instruction> cases;
    for (Mac mac : { kMov, kMul, kAdd, kMad, kDp3, kDph, kDp4, kDst, kMin, kMax, kSlt, kSge }) {
        Instruction i = to_temp(mac, constant(), constant(), constant(), 0);
        i.constant = 1;
        cases.push_back(i);
    }
    for (Ilu ilu : { kIluMov, kRcp, kRcc, kRsq, kExp, kLog, kLit }) {
        Instruction i;
        i.ilu = ilu;
        i.c = constant();
        i.constant = 2;
        i.ilu_mask = kAll;
        cases.push_back(i);
    }
    for (const Instruction & i : cases) {
        CAPTURE(int(i.mac));
        CAPTURE(int(i.ilu));
        const std::vector<uint32_t> words = with_end({ i });
        const AffineResult rows = set.affine(words, set.inputs());
        REQUIRE(rows.failure == AffineFailure::kNone);
        std::vector<uint32_t> prefix(words.begin(), words.end() - 8);
        float before[4];
        built(prefix).run(set.v, set.c, before);
        CHECK(rows.x.k[4] == before[0]);
        CHECK(rows.y.k[4] == before[1]);
        CHECK(rows.w.k[4] == before[3]);
        for (int j = 0; j < 4; j++) CHECK(rows.x.k[j] == 0);
    }
}

TEST_CASE("an infinity or NaN that the GPU might turn into another number than the CPU is unknown") {
    // the GPU's MUL makes 0 * infinity 0 (host/shaders.cpp Mul), the CPU run NaN, and a MIN after it hides the
    // difference: the CPU's min(5, NaN) is 5, the GPU's min(5, 0) is 0
    Constants set;
    set.c[1][0] = INFINITY;
    set.c[2][0] = 0;
    set.c[3][0] = 5;
    Instruction big = to_temp(kMov, constant(), {}, {}, 2);
    big.constant = 1;
    Instruction times = to_temp(kMul, temp(2), constant(), {}, 0);
    times.constant = 2;
    Instruction least = to_temp(kMin, constant(), temp(0), {}, 0);
    least.constant = 3;
    CHECK(set.affine(with_end({ big, times }), set.inputs()).failure == AffineFailure::kUnknownLane);
    CHECK(set.affine(with_end({ big, times, least }), set.inputs()).failure == AffineFailure::kUnknownLane);
    for (Mac mac : { kMin, kMax, kSlt, kSge }) {
        CAPTURE(int(mac));
        Instruction i = to_temp(mac, temp(2), constant(), {}, 0);
        i.constant = 3;
        CHECK(set.affine(with_end({ big, i }), set.inputs()).failure == AffineFailure::kUnknownLane);
    }
    for (Ilu ilu : { kRcp, kRcc, kRsq, kExp, kLog, kLit }) {
        CAPTURE(int(ilu));
        Instruction i;
        i.ilu = ilu;
        i.c = temp(2);
        i.temp = 0;
        i.ilu_mask = kAll;
        CHECK(set.affine(with_end({ big, i }), set.inputs()).failure == AffineFailure::kUnknownLane);
    }
    // a copy keeps it, and the box test then finds it (not finite)
    CHECK(set.affine(with_end({ big, to_temp(kMov, temp(2), {}, {}, 0) }), set.inputs()).failure ==
          AffineFailure::kNone);
}

TEST_CASE("RCC of a number the GPU would clamp differently from RCP is unknown") {
    Constants set;
    set.c[2][0] = 0.0f;
    Instruction i;
    i.ilu = kRcc;
    i.c = constant(swizzle(0, 0, 0, 0));
    i.constant = 2;
    i.ilu_mask = kAll;
    CHECK(set.affine(with_end({ i }), set.inputs()).failure == AffineFailure::kUnknownLane);
}

TEST_CASE("a constant past the registers, which the GPU reads as c0, is unknown") {
    Constants set;
    Instruction i = to_temp(kMov, constant(), {}, {}, 0);
    i.constant = 200;
    CHECK(set.affine(with_end({ i }), set.inputs()).failure == AffineFailure::kUnknownLane);
}

TEST_CASE("a load of a0 that also writes the position does on the GPU what the CPU run does not") {
    Constants set;
    Instruction load;
    load.mac = kArl;
    load.a = constant();
    load.constant = 7;
    load.out_mask = kAll;
    CHECK(set.affine(with_end({ load }), set.inputs()).failure == AffineFailure::kUnknownLane);
}

TEST_CASE("only a program that ends with the screen-space end is taken") {
    Constants set;
    const AffineInputs in = set.inputs();
    CHECK(set.affine(transform_program(input(), 10), in).failure == AffineFailure::kNone);
    std::vector<uint32_t> none;
    for (uint32_t lane = 0; lane < 4; lane++) append(none, dp4_to_position(input(), 10 + lane, lane));
    CHECK(set.affine(none, in).failure == AffineFailure::kEnd);
    CHECK_FALSE(ends_with_screen_space(built(none)));

    auto ending = [&](Instruction scale, Instruction offset) {
        std::vector<uint32_t> words = none;
        append(words, scale);
        append(words, offset);
        return set.affine(words, in).failure;
    };
    CHECK(ending(screen_end_scale(57), screen_end_offset()) == AffineFailure::kEnd);
    CHECK(ending(screen_end_scale(), screen_end_offset(60)) == AffineFailure::kEnd);
    Instruction wrong = screen_end_scale();
    wrong.c = temp(12, swizzle(2, 2, 2, 2));   // 1/z
    CHECK(ending(wrong, screen_end_offset()) == AffineFailure::kEnd);
    wrong = screen_end_scale();
    wrong.b = constant(swizzle(1, 1, 1, 1));
    CHECK(ending(wrong, screen_end_offset()) == AffineFailure::kEnd);
    wrong = screen_end_scale();
    wrong.a.negate = true;
    CHECK(ending(wrong, screen_end_offset()) == AffineFailure::kEnd);
    wrong = screen_end_scale();
    wrong.ilu = kRcp;
    CHECK(ending(wrong, screen_end_offset()) == AffineFailure::kEnd);
    wrong = screen_end_offset();
    wrong.b = temp(1, swizzle(1, 1, 1, 1));
    CHECK(ending(screen_end_scale(), wrong) == AffineFailure::kEnd);
    // something after the end
    std::vector<uint32_t> longer = transform_program(input(), 10);
    longer[longer.size() - 1] &= ~1u;
    append(longer, to_temp(kMov, constant(), {}, {}, 12));
    CHECK(set.affine(longer, in).failure == AffineFailure::kEnd);
}

TEST_CASE("the position that is a number is one too") {
    Constants set;
    const AffineResult rows = set.affine(transform_program(constant(), 10), set.inputs());
    REQUIRE(rows.failure == AffineFailure::kNone);
    for (int j = 0; j < 4; j++) CHECK(rows.x.k[j] == 0);
}
