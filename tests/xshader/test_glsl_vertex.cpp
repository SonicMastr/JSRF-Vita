#include <doctest/doctest.h>
#include <xshader/glsl_vertex.h>
#include <limits>

namespace {
using namespace xshader;
Instruction move_input(uint8_t input, Output output) {
    Instruction ins;
    ins.mac = MacOp::Mov;
    ins.a.type = RegType::Input;
    ins.input_index = input;
    ins.output = output;
    ins.output_mask = 15;
    ins.final = true;
    return ins;
}
}

TEST_CASE("GLSL vertex: required bindings use shared slots and declared inputs") {
    Program program;
    auto ins = move_input(7, Output::Pos);
    ins.mac = MacOp::Mad;
    ins.b.type = RegType::Constant;
    ins.b.index = 1; // shared constant_index, not Source.index, decides the slot
    ins.constant_index = -37;
    ins.c.type = RegType::Input;
    ins.c.index = 2; // shared input_index decides this slot too
    program.code.push_back(ins);
    VertexGlsl out;
    std::string reason;
    REQUIRE(build_glsl_vertex(program, {}, out, reason));
    CHECK(reason.empty());
    CHECK(out.inputs == std::vector<uint8_t>{7});
    CHECK(out.constants == std::vector<uint8_t>{59});
    const auto source = out.source;
    VertexGlslLimits limits;
    limits.declared_inputs = 0;
    REQUIRE(build_glsl_vertex(program, limits, out, reason));
    CHECK(out.inputs.empty());
    CHECK(out.constants == std::vector<uint8_t>{59});
    CHECK(out.source != source);
}

TEST_CASE("GLSL vertex: input and constant budgets reject without partial output") {
    Program program;
    for (uint8_t i = 0; i < 9; ++i) {
        auto ins = move_input(i, Output::D0);
        ins.final = i == 8;
        program.code.push_back(ins);
    }
    VertexGlsl out;
    std::string reason;
    CHECK_FALSE(build_glsl_vertex(program, {}, out, reason));
    CHECK(reason == "vertex attribute budget exceeded");
    CHECK(out.source.empty());
    CHECK(out.inputs.empty());
    program.code.clear();
    for (int i = 0; i < 3; ++i) {
        auto ins = move_input(0, Output::D0);
        ins.a.type = RegType::Constant;
        ins.constant_index = i - 1;
        ins.final = i == 2;
        program.code.push_back(ins);
    }
    VertexGlslLimits limits;
    limits.constants = 2;
    CHECK_FALSE(build_glsl_vertex(program, limits, out, reason));
    CHECK(reason == "vertex constant budget exceeded");
    CHECK(out.constants.empty());
}

TEST_CASE("GLSL vertex: unused fields and instructions after END do not consume bindings") {
    Program program;
    auto ins = move_input(3, Output::D0);
    ins.b.type = RegType::Constant;
    ins.relative = true; // MOV does not read this source
    program.code.push_back(ins);
    VertexGlsl out;
    std::string reason;
    REQUIRE(build_glsl_vertex(program, {}, out, reason));
    const auto source = out.source;
    CHECK(out.constants.empty());
    program.code.push_back(move_input(12, Output::T0));
    REQUIRE(build_glsl_vertex(program, {}, out, reason));
    CHECK(out.source == source);
    CHECK(out.inputs == std::vector<uint8_t>{3});
}

TEST_CASE("GLSL vertex: unsupported and malformed programs give explicit fallback") {
    VertexGlsl out;
    std::string reason;
    Program program;
    CHECK_FALSE(build_glsl_vertex(program, {}, out, reason));
    CHECK(reason == "vertex program has no END");
    auto ins = move_input(0, Output::Pos);
    ins.a.type = RegType::Constant;
    ins.relative = true;
    program.code = {ins};
    CHECK_FALSE(build_glsl_vertex(program, {}, out, reason));
    CHECK(reason == "relative vertex constants require CPU fallback");
    ins.relative = false;
    ins.mac = static_cast<MacOp>(14);
    program.code = {ins};
    CHECK_FALSE(build_glsl_vertex(program, {}, out, reason));
    CHECK(reason == "unsupported vertex MAC invalid MAC");
    ins.mac = MacOp::Mov;
    ins.a.type = RegType::Temp;
    ins.a.index = 13;
    program.code = {ins};
    CHECK_FALSE(build_glsl_vertex(program, {}, out, reason));
    CHECK(reason == "invalid vertex source");
    CHECK(out.source.empty());
    CHECK(out.constants.empty());
    ins.a.index = 0;
    ins.mac = MacOp::Nop;
    ins.ilu = static_cast<IluOp>(8);
    ins.output_from_ilu = true;
    program.code = {ins};
    CHECK_FALSE(build_glsl_vertex(program, {}, out, reason));
    CHECK(reason == "unsupported vertex ILU invalid ILU");
    ins.ilu = IluOp::Mov;
    ins.c.type = RegType::Temp;
    ins.c.swizzle[2] = 4;
    program.code = {ins};
    CHECK_FALSE(build_glsl_vertex(program, {}, out, reason));
    CHECK(reason == "invalid vertex source");
}

TEST_CASE("GLSL vertex: only used transcendental helpers consume shader source") {
    VertexGlsl out;
    std::string reason;
    auto ins = move_input(0, Output::T0);
    REQUIRE(build_glsl_vertex(Program{{ins}}, {}, out, reason));
    const std::string ordinary = out.source;
    for (const char* helper : {"vec4 nv_exp(", "vec4 nv_log(", "vec4 nv_lit("})
        CHECK(ordinary.find(helper) == std::string::npos);
    // An unreachable instruction must not change source/cache identity.
    auto unused = ins;
    unused.mac = MacOp::Nop; unused.ilu = IluOp::Lit;
    unused.output_from_ilu = true;
    REQUIRE(build_glsl_vertex(Program{{ins, unused}}, {}, out, reason));
    CHECK(out.source == ordinary);
    for (auto op : {IluOp::Exp, IluOp::Log, IluOp::Lit}) {
        auto active = unused;
        active.ilu = op;
        REQUIRE(build_glsl_vertex(Program{{active}}, {}, out, reason));
        CHECK((out.source.find("vec4 nv_exp(") != std::string::npos) == (op == IluOp::Exp));
        CHECK((out.source.find("vec4 nv_log(") != std::string::npos) == (op == IluOp::Log));
        CHECK((out.source.find("vec4 nv_lit(") != std::string::npos) == (op == IluOp::Lit));
    }
}

TEST_CASE("GLSL vertex: relative constants require the entire explicitly admitted array") {
    auto ins = move_input(3, Output::Pos);
    ins.a.type = RegType::Constant;
    ins.constant_index = -96; ins.relative = true;
    Program program{{ins}};
    VertexGlsl out;
    std::string reason;
    VertexGlslLimits limits;
    limits.relative_constants = true;
    CHECK_FALSE(build_glsl_vertex(program,limits,out,reason));
    CHECK(reason == "vertex constant budget exceeded");
    limits.constants = 192;
    REQUIRE_MESSAGE(build_glsl_vertex(program,limits,out,reason),reason);
    CHECK(out.relative_constants);
    REQUIRE(out.constants.size() == 192);
    CHECK(out.constants.front() == 0); CHECK(out.constants.back() == 191);
    CHECK(out.source.find("uniform vec4 nv_constants[192]") != std::string::npos);
    CHECK(out.source.find("nv_constant_at(nv_a0 + 0)") != std::string::npos);
    CHECK(out.source.find("safe_index") != std::string::npos);
    ins.relative = false; program.code = {ins};
    REQUIRE(build_glsl_vertex(program,limits,out,reason));
    CHECK_FALSE(out.relative_constants);
    CHECK(out.constants == std::vector<uint8_t>{0});
    CHECK(out.source.find("nv_constants[192]") == std::string::npos);
}

TEST_CASE("GLSL vertex: nonfinite and subnormal bound data requires CPU fallback") {
    VertexGlsl out;
    out.inputs = {3}; out.constants = {59};
    VertexIn inputs;
    float constants[192][4]{};
    std::string reason;
    REQUIRE(glsl_vertex_data_supported(out, constants, inputs, reason));
    const float exceptional[] = {std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity(),
                                 std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::min() * 0.5f};
    for (float value : exceptional) {
        CAPTURE(value);
        inputs.v[3][2] = value;
        CHECK_FALSE(glsl_vertex_data_supported(out, constants, inputs, reason));
        CHECK(reason == "exceptional vertex input requires CPU fallback");
        inputs.v[3][2] = 0;
        constants[59][1] = value;
        CHECK_FALSE(glsl_vertex_data_supported(out, constants, inputs, reason));
        CHECK(reason == "exceptional vertex constant requires CPU fallback");
        constants[59][1] = 0;
    }
    // Unread data cannot disqualify an otherwise supported draw.
    inputs.v[0][0] = std::numeric_limits<float>::quiet_NaN();
    constants[0][0] = std::numeric_limits<float>::infinity();
    inputs.v[3][0] = -0.0f; constants[59][3] = std::numeric_limits<float>::min();
    CHECK(glsl_vertex_data_supported(out, constants, inputs, reason));
    CHECK(reason.empty());
    inputs.v[3][0] = 1.0e30f;
    CHECK_FALSE(glsl_vertex_data_supported(out, constants, inputs, reason));
    CHECK(reason == "vertex input magnitude requires CPU fallback");
    inputs.v[3][0] = 0;
    constants[59][0] = -1.0e30f;
    CHECK_FALSE(glsl_vertex_data_supported(out, constants, inputs, reason));
    CHECK(reason == "vertex constant magnitude requires CPU fallback");
    constants[59][0] = 0;
    out.inputs = {16};
    CHECK_FALSE(glsl_vertex_data_supported(out, constants, inputs, reason));
    CHECK(reason == "invalid vertex input binding");
    out.inputs.clear(); out.constants = {192};
    CHECK_FALSE(glsl_vertex_data_supported(out, constants, inputs, reason));
    CHECK(reason == "invalid vertex constant binding");
}
