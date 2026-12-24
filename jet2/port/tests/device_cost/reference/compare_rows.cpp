// The constant rows gxm/constant_plan.h says a draw reads, held against Jet2's own generator and CPU interpreter (from
// the user's clone, compiled outside the repository): a program run with every row the plan does not claim set to NaN
// writes the same outputs, bit for bit, as with every row, for every vertex of the geometry the claim is made for.
//
//   compare_rows                     programs written by hand (program_words.h), on geometry made by chance
//   compare_rows <key file>...       the vertex programs of key files ("vp <mask> <words>...", tools/jet2shaders),
//                                    with the rows claimed for each and for geometry of 1 to 24 matrices
//
// run.sh builds it when the clone is there.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "../program_words.h"
#include "constant_plan.h"
#include "xd3d.h"

// What shaders.cpp reads from the rest of the host.
extern "C" {
DWORD D3D__RenderState[RS_MAX];
DWORD D3D__TextureState[4][32];
}
bool g_hostHdr;

extern float jet2_outputs[16][4];   // capture_outputs.py

using namespace jet2::gxm;
using namespace program_words;

namespace {

constexpr uint32_t kRegisters = 192;
constexpr uint32_t kFirstConstant = 20;   // c[0]'s row (Jet2 shaders.cpp VertexConstantsHead)

struct Program {
    std::string name;
    uint16_t attributes = 0;
    std::vector<uint32_t> words;
};

int popcount(uint16_t mask) { return __builtin_popcount(mask); }

// ---- geometry -------------------------------------------------------------------------------------------------------

struct Geometry {
    std::vector<float> vertices;   // a float4 for each attribute of the program's mask, lowest first
    uint32_t stride = 0, count = 0;
};

// Vertices whose address sources hold the addresses of `matrices` matrices (3 rows each, a few of them off an integer
// by a little), divided by the draw's scale where the program multiplies, and anything elsewhere.
Geometry geometry_of(Random& random, const Program& program, const ConstantPlan& plan, float scale, int matrices,
                     uint32_t count) {
    Geometry g;
    g.count = count;
    const uint32_t floats = 4 * popcount(program.attributes);
    g.stride = floats * 4;
    g.vertices.resize(size_t(floats) * count);
    for (float& value : g.vertices) value = random_value(random);
    std::vector<int> addresses;
    for (int i = 0; i < matrices; i++) addresses.push_back(3 * int(below(random, 25)));
    for (uint32_t v = 0; v < count; v++) {
        for (const AddressSource& source : plan.sources) {
            float value = float(addresses[below(random, uint32_t(addresses.size()))]);
            if (one_in(random, 16)) value += (float(below(random, 9)) - 4) * 0.00025f;   // beside an integer
            if (source.scaled) value = scale != 0 ? value / scale : 0;
            g.vertices[v * floats + source.slot * 4 + source.component] = source.negate ? -value : value;
        }
    }
    return g;
}

// The interpreter's v registers for vertex `v`: the attributes, and Jet2's default for the others.
void vertex_registers(const Program& program, const Geometry& g, uint32_t v, float inputs[16][4]) {
    const float* at = g.vertices.data() + size_t(v) * (g.stride / 4);
    for (int i = 0; i < 16; i++) {
        if (program.attributes >> i & 1) {
            memcpy(inputs[i], at, 16);
            at += 4;
        } else {
            const float fallback[4] = {0, 0, 0, 1};
            memcpy(inputs[i], fallback, 16);
        }
    }
}

// ---- one program over one geometry ----------------------------------------------------------------------------------

struct Run {
    float position[4];
    float outputs[16][4];
};

Run run(const Program& program, const float inputs[16][4], const float constants[kRegisters][4]) {
    Run out;
    memset(jet2_outputs, 0, sizeof jet2_outputs);
    RunVertexProgram(reinterpret_cast<const DWORD*>(program.words.data()), UINT(program.words.size() / 4), inputs,
                     constants, out.position);
    memcpy(out.outputs, jet2_outputs, sizeof out.outputs);
    return out;
}

// The vertices whose outputs differ when the registers outside `rows` are NaN.
uint32_t differing(const Program& program, const Geometry& g, const RowSet& rows, const float constants[kRegisters][4]) {
    static float cut[kRegisters][4];
    for (uint32_t c = 0; c < kRegisters; c++) {
        if (rows.has(kFirstConstant + c)) memcpy(cut[c], constants[c], 16);
        else for (float& lane : cut[c]) lane = nanf("");
    }
    uint32_t found = 0;
    for (uint32_t v = 0; v < g.count; v++) {
        float inputs[16][4];
        vertex_registers(program, g, v, inputs);
        const Run all = run(program, inputs, constants), some = run(program, inputs, cut);
        found += memcmp(&all, &some, sizeof all) != 0;
    }
    return found;
}

struct Totals {
    uint64_t cases = 0, vertices = 0, differences = 0, whole = 0, rows = 0, controls = 0, controls_seen = 0;
};

// The rows claimed for one geometry, checked against the interpreter; `control` also checks that leaving out one
// claimed palette row is seen.
uint32_t check(Random& random, const Program& program, const ConstantPlan& plan, int matrices, uint32_t count,
               Totals& totals) {
    static float constants[kRegisters][4];
    for (auto& row : constants)
        for (float& value : row) value = random_value(random);
    const float scales[] = {1, 3, 765.01f, 0.5f};
    const float scale = scales[below(random, 4)];
    if (plan.scale_at != ConstantPlan::kNoScale) {
        const uint32_t row = plan.scale_at / 16 - kFirstConstant, lane = plan.scale_at % 16 / 4;
        constants[row][lane] = scale;
    }
    const Geometry g = geometry_of(random, program, plan, scale, matrices, count);
    RowSet rows = plan.claim;
    if (plan.relative) {
        const std::vector<AddressColumn> columns = address_columns(g.vertices.data(), g.stride, g.count, plan.columns);
        if (!plan.narrow || !address_rows(plan, columns, scale, rows)) {
            rows = plan.claim;
            totals.whole++;
        }
    }
    totals.cases++;
    totals.vertices += g.count;
    totals.rows += rows.count();
    totals.differences += differing(program, g, rows, constants);
    if (plan.relative) {
        std::vector<uint32_t> palette;
        for (uint32_t row = kFirstConstant; row < kFirstConstant + kRegisters; row++)
            if (rows.has(row) && !plan.fixed.has(row)) palette.push_back(row);
        if (!palette.empty()) {
            const uint32_t left_out = palette[below(random, uint32_t(palette.size()))];
            RowSet one_less;
            for (uint32_t row = 0; row < kMaxRows; row++)
                if (rows.has(row) && row != left_out) one_less.add(row);
            totals.controls++;
            totals.controls_seen += differing(program, g, one_less, constants) != 0;
        }
    }
    return rows.count();
}

ConstantPlan plan_of(const Program& program) {
    const std::string source = ProgramVertexSource(reinterpret_cast<const DWORD*>(program.words.data()),
                                                   UINT(program.words.size() / 4), program.attributes);
    return constant_plan(source, program.attributes);
}

// ---- programs written by hand ---------------------------------------------------------------------------------------

// mul r2.<mask>, v<v>, c[96].xxxx
Instruction scaled_address(uint32_t v, uint32_t mask) {
    Instruction i;
    i.mac = kMul;
    i.a = input();
    i.b = constant(swizzle(0, 0, 0, 0));
    i.input = v;
    i.constant = 96;
    i.temp = 2;
    i.mac_mask = mask;
    return i;
}

Instruction load_address(Operand from, uint32_t v = 0) {
    Instruction i;
    i.mac = kArl;
    i.a = from;
    i.input = v;
    return i;
}

// dp4 o<output>.<mask>, v0, c[offset + a0]
Instruction palette_dot(uint32_t offset, uint32_t output, uint32_t mask) {
    Instruction i;
    i.mac = kDp4;
    i.a = input();
    i.b = constant();
    i.input = 0;
    i.constant = offset;
    i.relative = true;
    i.out_mask = mask;
    i.out_address = output;
    return i;
}

Instruction fixed_dot(uint32_t index, uint32_t output, uint32_t mask) {
    Instruction i = palette_dot(index, output, mask);
    i.relative = false;
    return i;
}

std::vector<Instruction> matrix_reads(uint32_t offset, uint32_t output) {
    return {palette_dot(offset, output, 8), palette_dot(offset + 1, output, 4), palette_dot(offset + 2, output, 2)};
}

Program make(const char* name, uint16_t attributes, std::vector<Instruction> instructions) {
    Program program;
    program.name = name;
    program.attributes = attributes;
    instructions.back().end = true;
    for (const Instruction& i : instructions) append(program.words, i);
    return program;
}

std::vector<Instruction> joined(std::initializer_list<std::vector<Instruction>> parts) {
    std::vector<Instruction> all;
    for (const std::vector<Instruction>& part : parts) all.insert(all.end(), part.begin(), part.end());
    return all;
}

std::vector<Program> written_programs() {
    const uint16_t kSkinned = 1 | 1u << 2;
    const Operand x = temp(2, swizzle(0, 0, 0, 0)), y = temp(2, swizzle(1, 1, 1, 1));
    const Operand z = temp(2, swizzle(2, 2, 2, 2)), w = temp(2, swizzle(3, 3, 3, 3));
    std::vector<Program> programs;
    programs.push_back(make("one matrix, the address from the input", kSkinned,
                            joined({{load_address(input(swizzle(0, 0, 0, 0)), 2)}, matrix_reads(96, 0),
                                    matrix_reads(96, 3)})));
    programs.push_back(make("two matrices, scaled", kSkinned,
                            joined({{scaled_address(2, 0xC), load_address(x)}, matrix_reads(100, 0), {load_address(y)},
                                    matrix_reads(100, 3), matrix_reads(103, 9)})));
    programs.push_back(make("four matrices, scaled", kSkinned,
                            joined({{scaled_address(2, kAll), load_address(x)}, matrix_reads(100, 0),
                                    {load_address(y)}, matrix_reads(100, 3), {load_address(z)}, matrix_reads(100, 4),
                                    {load_address(w)}, matrix_reads(103, 9)})));
    programs.push_back(make("an offset below and one above the palette", kSkinned,
                            joined({{load_address(input(swizzle(0, 0, 0, 0)), 2)}, matrix_reads(1, 0),
                                    matrix_reads(188, 3)})));
    programs.push_back(make("a negated address from the second attribute", 1 | 1u << 5,
                            joined({{load_address(input(swizzle(2, 2, 2, 2), true), 5)}, matrix_reads(96, 0)})));
    programs.push_back(make("a read before the address is loaded", kSkinned,
                            joined({matrix_reads(110, 3), {load_address(input(swizzle(0, 0, 0, 0)), 2)},
                                    matrix_reads(96, 0)})));
    programs.push_back(make("no relative read", 1,
                            {fixed_dot(10, 0, 8), fixed_dot(58, 0, 4), fixed_dot(59, 3, kAll), fixed_dot(96, 9, 1)}));
    return programs;
}

int run_written() {
    Random random(4242);
    Totals totals;
    int narrow_failures = 0;
    for (const Program& program : written_programs()) {
        const ConstantPlan plan = plan_of(program);
        if (!plan.known || (plan.relative && !plan.narrow)) {
            printf("compare_rows: \"%s\" is not analyzed\n", program.name.c_str());
            narrow_failures++;
            continue;
        }
        Totals mine;
        for (int n = 0; n < 2000; n++)
            check(random, program, plan, 1 + int(below(random, 6)), 3 + below(random, 30), mine);
        printf("compare_rows: %-46s %6.1f of %u rows, %llu differing vertices\n", program.name.c_str(),
               double(mine.rows) / mine.cases, unsigned(plan.rows), static_cast<unsigned long long>(mine.differences));
        totals.cases += mine.cases;
        totals.vertices += mine.vertices;
        totals.differences += mine.differences;
        totals.whole += mine.whole;
        totals.controls += mine.controls;
        totals.controls_seen += mine.controls_seen;
    }
    printf("compare_rows: %llu geometries, %llu vertices: %llu differ with the other rows NaN; %llu took the whole "
           "palette; a claimed row left out is seen in %llu of %llu\n",
           static_cast<unsigned long long>(totals.cases), static_cast<unsigned long long>(totals.vertices),
           static_cast<unsigned long long>(totals.differences), static_cast<unsigned long long>(totals.whole),
           static_cast<unsigned long long>(totals.controls_seen), static_cast<unsigned long long>(totals.controls));
    // Most left-out rows change an output; a row only a lane of zero weight multiplies need not.
    return totals.differences != 0 || narrow_failures != 0 || totals.controls_seen * 2 < totals.controls;
}

// ---- programs from key files ----------------------------------------------------------------------------------------

std::vector<Program> key_programs(const char* path) {
    std::vector<Program> programs;
    std::ifstream file(path);
    std::string line;
    while (std::getline(file, line)) {
        std::istringstream in(line);
        std::string stage, mask, word;
        if (!(in >> stage >> mask) || stage != "vp") continue;
        Program program;
        program.name = std::to_string(programs.size());
        program.attributes = uint16_t(strtoul(mask.c_str(), nullptr, 16));
        while (in >> word) program.words.push_back(uint32_t(strtoul(word.c_str(), nullptr, 16)));
        programs.push_back(program);
    }
    return programs;
}

int run_keys(int argc, char** argv) {
    std::vector<Program> programs;
    for (int i = 1; i < argc; i++)
        for (const Program& program : key_programs(argv[i])) programs.push_back(program);
    Random random(77);
    const int kShapes[] = {1, 2, 4, 8, 16, 24};
    uint64_t fixed_rows = 0, fixed_total = 0, differences = 0, whole = 0, unknown = 0, controls = 0, seen = 0;
    int plain = 0, relative = 0, narrow = 0;
    double by_shape[6] = {};
    for (const Program& program : programs) {
        const ConstantPlan plan = plan_of(program);
        if (!plan.known) {
            unknown++;
            continue;
        }
        if (!plan.relative) {
            plain++;
            fixed_rows += plan.claim.count();
            fixed_total += plan.rows;
            Totals totals;
            for (int n = 0; n < 20; n++) check(random, program, plan, 1, 16, totals);
            differences += totals.differences;
            continue;
        }
        relative++;
        narrow += plan.narrow;
        if (!plan.narrow) {
            printf("compare_rows: key %s reads through an address that is not a vertex input\n", program.name.c_str());
            continue;
        }
        for (int shape = 0; shape < 6; shape++) {
            Totals totals;
            for (int n = 0; n < 40; n++) check(random, program, plan, kShapes[shape], 64, totals);
            by_shape[shape] += double(totals.rows) / totals.cases;
            differences += totals.differences;
            whole += totals.whole;
            controls += totals.controls;
            seen += totals.controls_seen;
        }
    }
    printf("compare_rows: %zu programs: %d without a relative read (%.1f of %.1f rows a program), %d with one (%d "
           "narrowed), %llu unknown\n",
           programs.size(), plain, plain ? double(fixed_rows) / plain : 0, plain ? double(fixed_total) / plain : 0,
           relative, narrow, static_cast<unsigned long long>(unknown));
    for (int shape = 0; shape < 6 && narrow; shape++)
        printf("compare_rows: geometry of %2d matrices: %6.1f rows a program\n", kShapes[shape], by_shape[shape] / narrow);
    printf("compare_rows: %llu vertices differ with the unclaimed rows NaN; %llu took the whole palette; a claimed row "
           "left out is seen in %llu of %llu\n",
           static_cast<unsigned long long>(differences), static_cast<unsigned long long>(whole),
           static_cast<unsigned long long>(seen), static_cast<unsigned long long>(controls));
    return differences != 0;
}

}  // namespace

int main(int argc, char** argv) { return argc > 1 ? run_keys(argc, argv) : run_written(); }
