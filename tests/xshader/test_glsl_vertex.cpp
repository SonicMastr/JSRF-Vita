#include <doctest/doctest.h>
#include <xshader/glsl_vertex.h>
#include <xshader/vertex_domain.h>
#include <xshader/cg_vertex.h>
#include <limits>
#include <cmath>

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

TEST_CASE("GPU vertex: native Cg shares bindings instructions and explicit input arguments") {
    auto ins = move_input(7,Output::Pos);
    ins.mac = MacOp::Mad; ins.b.type = ins.c.type = RegType::Constant;
    ins.constant_index = -37;
    Program program{{ins}};
    VertexGlsl glsl;
    VertexCg cg;
    std::string reason;
    REQUIRE(build_glsl_vertex(program,{},glsl,reason));
    REQUIRE(build_cg_vertex(program,{},cg,reason));
    CHECK(cg.inputs == glsl.inputs); CHECK(cg.constants == glsl.constants);
    CHECK(cg.source.find("precision highp") == std::string::npos);
    CHECK(cg.source.find("attribute ") == std::string::npos);
    CHECK(cg.source.find("vec4") == std::string::npos);
    // M17-D6: static bindings are one register buffer, in slot order.
    CHECK(cg.source.find("#pragma register_buffer BUFFER[0]\n") != std::string::npos);
    CHECK(cg.source.find("uniform float4 nv_constant_59 : BUFFER[0];") != std::string::npos);
    CHECK(cg.source.find("memory_buffer") == std::string::npos);
    CHECK(cg.source.find("out float nv_fog, float4 nv_input_7)") != std::string::npos);
    CHECK(cg.source.find("nv_mac.x = nv_add(nv_mul(nv_a.x, nv_b.x), nv_c.x);") != std::string::npos);
    VertexCgLimits limits;
    limits.declared_inputs = 0;
    REQUIRE(build_cg_vertex(program,limits,cg,reason));
    CHECK(cg.inputs.empty());
    CHECK(cg.source.find("nv_input_7") == std::string::npos);
    CHECK(cg.source.find("float4(0.0).xyzw") != std::string::npos);
    limits.auxiliary_outputs = true;
    REQUIRE(build_cg_vertex(program,limits,cg,reason));
    CHECK(cg.auxiliary_outputs);
    CHECK(cg.source.find("out float4 nv_pts, out float4 nv_b0, out float4 nv_b1") != std::string::npos);
    ins.relative = true; program.code = {ins};
    limits.relative_constants = true; limits.constants = 192;
    REQUIRE(build_cg_vertex(program,limits,cg,reason));
    CHECK(cg.relative_constants); CHECK(cg.constants.size() == 192);
    CHECK(cg.source.find("#pragma memory_buffer BUFFER[0]\n") != std::string::npos);
    CHECK(cg.source.find("uniform float4 nv_constants[192] : BUFFER[0];") != std::string::npos);
    CHECK(cg.source.find("register_buffer") == std::string::npos);
    CHECK(cg.source.find("nv_constant_59") == std::string::npos);
    CHECK(cg.source.find("float4 nv_constant_at(int nv_index)") != std::string::npos);
    program.code[0].final = false;
    CHECK_FALSE(build_cg_vertex(program,limits,cg,reason));
    CHECK(cg.source.empty()); CHECK(reason == "vertex program has no END");
}

TEST_CASE("GLSL vertex: intermediate admission rejects finite-binding division through zero and chained overflow") {
    VertexInputRanges inputs{};
    VertexConstantRanges constants{};
    std::string reason;
    Instruction ins;
    ins.ilu = IluOp::Rcp; ins.c.type = RegType::Constant;
    ins.ilu_temp_mask = 15; ins.final = true;
    Program program{{ins}};
    CHECK_FALSE(vertex_intermediates_supported(program,inputs,constants,reason));
    CHECK_FALSE(reason.empty());
    constants[96][0] = {2,4};
    CHECK(vertex_intermediates_supported(program,inputs,constants,reason));
    constants[96][0] = {-2,2};
    CHECK_FALSE(vertex_intermediates_supported(program,inputs,constants,reason));
    constants[96][0] = {-4,-2};
    CHECK(vertex_intermediates_supported(program,inputs,constants,reason));
    // All bindings pass the preliminary 2^62 gate. The second multiply
    // overflows float32; checking only the original bindings misses it.
    auto mul = move_input(0, Output::None);
    mul.mac = MacOp::Mul; mul.b.type = RegType::Constant;
    mul.mac_temp_mask = 15; mul.final = false;
    auto again = mul; again.a.type = RegType::Temp; again.final = true;
    for (auto& lane : inputs[0]) lane = {0x1p62f,0x1p62f};
    for (auto& lane : constants[96]) lane = {0x1p62f,0x1p62f};
    CHECK_FALSE(vertex_intermediates_supported(Program{{mul,again}},inputs,constants,reason));
    for (auto& lane : inputs[0]) lane = {-2,3};
    for (auto& lane : constants[96]) lane = {.5f,2};
    CHECK(vertex_intermediates_supported(Program{{mul,again}},inputs,constants,reason));
}

TEST_CASE("GLSL vertex: source admission checks used operands and outward-rounded temporary endpoints") {
    VertexInputRanges inputs{};
    VertexConstantRanges constants{};
    std::string reason;
    auto move = move_input(0,Output::Pos);
    for (auto& lane : inputs[0]) lane = {1,2};
    for (auto& lane : constants[96]) lane = {std::numeric_limits<float>::quiet_NaN(),0};
    move.b.type = move.c.type = RegType::Constant;
    CHECK(vertex_intermediates_supported(Program{{move}},inputs,constants,reason));
    move.mac = MacOp::Add; // ADD reads C; MOV above does not.
    CHECK_FALSE(vertex_intermediates_supported(Program{{move}},inputs,constants,reason));
    CHECK(reason == "vertex intermediate range requires CPU fallback at instruction 0");
    move.mac = MacOp::Mov; move.b.swizzle[0] = 4;
    CHECK_FALSE(vertex_intermediates_supported(Program{{move}},inputs,constants,reason));
    CHECK(reason == "invalid vertex intermediate program"); // Unused source metadata still validates.

    // A normal divisor just above FLT_MIN produces a finite reciprocal whose
    // outward approximation crosses the admission headroom. The later MOV
    // must validate its temp source even though the RCP operation succeeded.
    const float divisor = std::nextafter(std::numeric_limits<float>::min(),1.0f);
    for (auto& lane : inputs[0]) lane = {divisor,divisor};
    Instruction reciprocal;
    reciprocal.ilu = IluOp::Rcp; reciprocal.c.type = RegType::Input;
    reciprocal.ilu_temp_mask = 15; reciprocal.final = true;
    CHECK(vertex_intermediates_supported(Program{{reciprocal}},inputs,constants,reason));
    auto later = move_input(0,Output::Pos); later.a.type = RegType::Temp;
    reciprocal.final = false;
    CHECK_FALSE(vertex_intermediates_supported(Program{{reciprocal,later}},inputs,constants,reason));
    CHECK(reason == "vertex intermediate range requires CPU fallback at instruction 1");
}

TEST_CASE("GLSL vertex: qualified RCC crossing-zero ranges retain finite clamps and other domain guards") {
    VertexInputRanges inputs{};
    VertexConstantRanges constants{};
    Instruction reciprocal;
    reciprocal.ilu = IluOp::Rcc; reciprocal.c.type = RegType::Input;
    reciprocal.ilu_temp_mask = 15; reciprocal.final = true;
    Program program{{reciprocal}};
    VertexDomainOptions qualified; qualified.clamped_reciprocal_zero = true;
    std::string reason;
    for (VertexRange range : {VertexRange{0,0},VertexRange{-0.0f,-0.0f},VertexRange{-1,1}}) {
        for (auto& lane : inputs[0]) lane = range;
        CHECK_FALSE(vertex_intermediates_supported(program,inputs,constants,reason));
        CHECK(vertex_intermediates_supported(program,inputs,constants,reason,qualified));
        CHECK(reason.empty());
    }
    for (auto op : {IluOp::Rcp,IluOp::Rsq}) {
        program.code[0].ilu = op;
        CHECK_FALSE(vertex_intermediates_supported(program,inputs,constants,reason,qualified));
    }
    program.code[0].ilu = IluOp::Rcc;
    for (auto& lane : inputs[0]) lane = {std::numeric_limits<float>::quiet_NaN(),0};
    CHECK_FALSE(vertex_intermediates_supported(program,inputs,constants,reason,qualified));
    for (auto& lane : inputs[0]) lane = {2,1};
    CHECK_FALSE(vertex_intermediates_supported(program,inputs,constants,reason,qualified));
    // The clamped reciprocal remains bounded at 2^64. Two further multiplies
    // by 2^61 must still reject overflow instead of broadening that contract.
    for (auto& lane : inputs[0]) lane = {-1,1};
    for (auto& lane : constants[96]) lane = {0x1p61f,0x1p61f};
    auto multiply = move_input(0,Output::None);
    multiply.mac = MacOp::Mul; multiply.a.type = RegType::Temp;
    multiply.b.type = RegType::Constant; multiply.mac_temp_mask = 15;
    program.code[0].final = false; multiply.final = false;
    auto overflow = multiply; overflow.final = true;
    program.code.push_back(multiply); program.code.push_back(overflow);
    CHECK_FALSE(vertex_intermediates_supported(program,inputs,constants,reason,qualified));
    CHECK(reason == "vertex intermediate range requires CPU fallback at instruction 2");
}

TEST_CASE("GLSL vertex: intermediate ranges retain normalization masks r12 and paired ARL ordering") {
    VertexInputRanges inputs{};
    VertexConstantRanges constants{};
    std::string reason;
    auto dot = move_input(0,Output::None);
    dot.mac = MacOp::Dp3; dot.b = dot.a;
    dot.mac_temp_mask = 8; dot.final = false;
    Instruction reciprocal;
    reciprocal.ilu = IluOp::Rsq; reciprocal.c.type = RegType::Temp;
    reciprocal.final = true;
    inputs[0] = {{{-2,2},{.25f,.5f},{-2,2},{1,1}}};
    CHECK(vertex_intermediates_supported(Program{{dot,reciprocal}},inputs,constants,reason));
    inputs[0][1] = {-.5f,.5f};
    CHECK_FALSE(vertex_intermediates_supported(Program{{dot,reciprocal}},inputs,constants,reason));

    auto move = move_input(0,Output::None); move.mac_temp_mask = 1; move.final = false;
    auto masked = move; masked.mac_temp_mask = 14;
    reciprocal.ilu = IluOp::Rcp;
    for (auto& lane : reciprocal.c.swizzle) lane = 3;
    // The XYZ write must not overwrite W=1, including the r12 alias.
    for (auto target : {uint8_t(0),uint8_t(12)}) {
        move.mac_temp = masked.mac_temp = reciprocal.c.index = target;
        CHECK(vertex_intermediates_supported(Program{{move,masked,reciprocal}},inputs,constants,reason));
    }
    reciprocal.c.index = 12;
    auto position = move_input(0,Output::Pos); position.output_mask = 1; position.final = false;
    inputs[0][3] = {};
    CHECK_FALSE(vertex_intermediates_supported(Program{{position,reciprocal}},inputs,constants,reason));

    Instruction paired;
    paired.mac = MacOp::Arl; paired.a.type = RegType::Input;
    paired.ilu = IluOp::Rcp; paired.c.type = RegType::Constant; paired.relative = true;
    inputs[0][0] = {1,1}; constants[96][0] = {}; constants[97][0] = {2,2};
    paired.final = true;
    // ILU reads c[a0+0] with old a0=0, not the simultaneous ARL result=1.
    CHECK_FALSE(vertex_intermediates_supported(Program{{paired}},inputs,constants,reason));
    constants[96][0] = {2,2};
    CHECK(vertex_intermediates_supported(Program{{paired}},inputs,constants,reason));
    paired.final = false;
    Instruction later;
    later.ilu = IluOp::Rcp; later.c.type = RegType::Constant;
    later.relative = true; later.final = true;
    constants[97][0] = {};
    CHECK_FALSE(vertex_intermediates_supported(Program{{paired,later}},inputs,constants,reason));
    CHECK(reason == "vertex intermediate range requires CPU fallback at instruction 1");
    inputs[0][0] = {-1000,-1000};
    CHECK_FALSE(vertex_intermediates_supported(Program{{paired,later}},inputs,constants,reason)); // out of range reads zero
}

TEST_CASE("GLSL vertex: determined comparisons preserve nonzero reciprocal domains") {
    VertexInputRanges inputs{};
    VertexConstantRanges constants{};
    std::string reason;
    auto compare = move_input(0,Output::None);
    compare.b.type = RegType::Constant;
    compare.mac_temp_mask = 15; compare.final = false;
    Instruction reciprocal;
    reciprocal.ilu = IluOp::Rcp; reciprocal.c.type = RegType::Temp;
    reciprocal.final = true;
    for (auto op : {MacOp::Slt,MacOp::Sge}) {
        compare.mac = op;
        for (auto& lane : constants[96]) lane = {1,2};
        for (auto& lane : inputs[0]) lane = op == MacOp::Slt ? VertexRange{-2,0} : VertexRange{2,3};
        CHECK(vertex_intermediates_supported(Program{{compare,reciprocal}},inputs,constants,reason));
        CHECK(reason.empty());
        for (auto& lane : inputs[0]) lane = {1,1};
        for (auto& lane : constants[96]) lane = {1,1};
        CHECK(vertex_intermediates_supported(Program{{compare,reciprocal}},inputs,constants,reason) == (op == MacOp::Sge));
        // Overlap and a single equality at the wrong edge still include zero.
        for (auto& lane : inputs[0]) lane = {0,2};
        CHECK_FALSE(vertex_intermediates_supported(Program{{compare,reciprocal}},inputs,constants,reason));
        for (auto& lane : inputs[0]) lane = op == MacOp::Slt ? VertexRange{-2,1} : VertexRange{0,1};
        CHECK_FALSE(vertex_intermediates_supported(Program{{compare,reciprocal}},inputs,constants,reason));
    }
}

TEST_CASE("GLSL vertex: determined false comparisons and signed zero preserve zero guards") {
    VertexInputRanges inputs{};
    VertexConstantRanges constants{};
    std::string reason;
    auto compare = move_input(0,Output::None);
    compare.b.type = RegType::Constant;
    compare.mac_temp_mask = 15; compare.final = false;
    auto subtract = move_input(0,Output::None);
    subtract.mac = MacOp::Add; subtract.a.type = RegType::Constant;
    subtract.c.type = RegType::Temp; subtract.c.negate = true;
    subtract.constant_index = 1; subtract.mac_temp_mask = 15; subtract.final = false;
    for (auto& lane : constants[97]) lane = {1,1};
    Instruction reciprocal;
    reciprocal.ilu = IluOp::Rcp; reciprocal.c.type = RegType::Temp;
    reciprocal.final = true;
    for (auto op : {MacOp::Slt,MacOp::Sge}) {
        compare.mac = op;
        for (auto& lane : inputs[0]) lane = op == MacOp::Slt ? VertexRange{2,3} : VertexRange{-2,0};
        for (auto& lane : constants[96]) lane = {1,2};
        CHECK(vertex_intermediates_supported(Program{{compare,subtract,reciprocal}},inputs,constants,reason));
        CHECK_FALSE(vertex_intermediates_supported(Program{{compare,reciprocal}},inputs,constants,reason));
        for (auto& lane : inputs[0]) lane = {-0.0f,0.0f};
        for (auto& lane : constants[96]) lane = {0.0f,-0.0f};
        CHECK(vertex_intermediates_supported(Program{{compare,reciprocal}},inputs,constants,reason) == (op == MacOp::Sge));
        // CPU/GPU FZ can collapse subnormal endpoints to zero. Do not tighten
        // these comparisons using the host's current floating-point mode.
        const float tiny = std::numeric_limits<float>::denorm_min();
        for (auto& lane : inputs[0]) lane = {tiny,tiny};
        for (auto& lane : constants[96]) lane = {0,0};
        CHECK_FALSE(vertex_intermediates_supported(Program{{compare,reciprocal}},inputs,constants,reason));
        CHECK_FALSE(vertex_intermediates_supported(Program{{compare,subtract,reciprocal}},inputs,constants,reason));
    }
}

TEST_CASE("GLSL vertex: intermediate admission covers finite special functions and rejects their exceptional domains") {
    VertexInputRanges inputs{};
    VertexConstantRanges constants{};
    std::string reason;
    Instruction ins; ins.c.type = RegType::Constant; ins.final = true;
    for (auto op : {IluOp::Rcp,IluOp::Rcc,IluOp::Rsq,IluOp::Exp,IluOp::Log,IluOp::Lit}) {
        CAPTURE(op);
        ins.ilu = op;
        constants[96] = {{{.25f,.5f},{.5f,2},{0,0},{-2,2}}};
        CHECK(vertex_intermediates_supported(Program{{ins}},inputs,constants,reason));
    }
    for (auto op : {IluOp::Rcp,IluOp::Rcc,IluOp::Rsq,IluOp::Log}) {
        ins.ilu = op; constants[96][0] = {-1,1};
        CHECK_FALSE(vertex_intermediates_supported(Program{{ins}},inputs,constants,reason));
    }
    ins.ilu = IluOp::Exp; constants[96][0] = {127,129};
    CHECK_FALSE(vertex_intermediates_supported(Program{{ins}},inputs,constants,reason));
    ins.ilu = IluOp::Lit;
    constants[96] = {{{1,1},{0,0},{0,0},{-1,-1}}};
    CHECK_FALSE(vertex_intermediates_supported(Program{{ins}},inputs,constants,reason));
    constants[96][0] = {-2,0}; // branch never evaluates the exceptional power
    CHECK(vertex_intermediates_supported(Program{{ins}},inputs,constants,reason));
    constants[96][0] = {1,1}; constants[96][3] = {};
    CHECK(vertex_intermediates_supported(Program{{ins}},inputs,constants,reason)); // zero power even with base zero
    constants[96][3] = {1,2};
    CHECK(vertex_intermediates_supported(Program{{ins}},inputs,constants,reason));
    // Ordinary normal bindings can multiply into a subnormal. A GPU FZ
    // result must not become an admitted RSQ/LOG zero operand.
    auto tiny = move_input(0,Output::None);
    tiny.mac = MacOp::Mul; tiny.b.type = RegType::Constant;
    tiny.mac_temp_mask = 15; tiny.final = false;
    for (auto& lane : inputs[0]) lane = {0x1p-80f,0x1p-80f};
    for (auto& lane : constants[96]) lane = {0x1p-60f,0x1p-60f};
    ins.c.type = RegType::Temp;
    for (auto op : {IluOp::Rsq,IluOp::Log,IluOp::Rcp,IluOp::Rcc}) {
        ins.ilu = op;
        CHECK_FALSE(vertex_intermediates_supported(Program{{tiny,ins}},inputs,constants,reason));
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

TEST_CASE("GLSL vertex: auxiliary exports are opt in without widening ordinary CPU vertices") {
    Instruction ins;
    ins.mac = MacOp::Mov; ins.a.type = RegType::Input; ins.input_index = 3;
    ins.output = Output::B0; ins.output_mask = 15; ins.final = true;
    Program program{{ins}};
    VertexGlsl ordinary, extended;
    std::string reason;
    REQUIRE(build_glsl_vertex(program, {}, ordinary, reason));
    CHECK_FALSE(ordinary.auxiliary_outputs);
    const auto source = ordinary.source;
    VertexGlslLimits limits; limits.auxiliary_outputs = true;
    REQUIRE(build_glsl_vertex(program, limits, extended, reason));
    REQUIRE(extended.auxiliary_outputs);
    CHECK(extended.inputs == ordinary.inputs); CHECK(extended.constants == ordinary.constants);
    CHECK(extended.source != source);
    REQUIRE(build_glsl_vertex(program, {}, ordinary, reason));
    CHECK(ordinary.source == source);
    CHECK(sizeof(VertexOut) == 116); // Ordinary CPU geometry bandwidth contract.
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

namespace {
// M16 bounded vertex arithmetic: a MAC instruction over input v0 and c[0].
Instruction bounded_mac(MacOp op, Output output) {
    Instruction ins;
    ins.mac = op; ins.output = output; ins.output_mask = 15; ins.final = true;
    ins.a.type = RegType::Input; ins.b.type = RegType::Constant; ins.c.type = RegType::Constant;
    return ins;
}
VertexGlslLimits bounded_limits() {
    VertexGlslLimits limits;
    limits.arithmetic = VertexArithmetic::Bounded;
    return limits;
}
bool contains(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }
}

TEST_CASE("GLSL vertex: bounded arithmetic is opt in and leaves strict source unchanged") {
    Program program{{bounded_mac(MacOp::Mad, Output::T0)}};
    VertexGlsl strict, explicit_strict, bounded;
    std::string reason;
    REQUIRE(build_glsl_vertex(program, {}, strict, reason));
    VertexGlslLimits limits;
    limits.arithmetic = VertexArithmetic::Strict;
    REQUIRE(build_glsl_vertex(program, limits, explicit_strict, reason));
    CHECK(explicit_strict.source == strict.source);
    CHECK(strict.arithmetic == VertexArithmetic::Strict);
    CHECK_FALSE(contains(strict.source, "nv_mulf"));
    CHECK(contains(strict.source, "nv_mac.x = nv_add(nv_mul(nv_a.x, nv_b.x), nv_c.x);"));
    // Each of the four lanes has one strict product and one strict sum.
    CHECK(strict.strict_operations == 8); CHECK(strict.bounded_operations == 0);
    REQUIRE(build_glsl_vertex(program, bounded_limits(), bounded, reason));
    CHECK(bounded.arithmetic == VertexArithmetic::Bounded);
    CHECK(bounded.inputs == strict.inputs); CHECK(bounded.constants == strict.constants);
    CHECK(contains(bounded.source, "float nv_mulf(float left, float right)"));
    CHECK(contains(bounded.source, "nv_mac.x = nv_mulf(nv_a.x, nv_b.x) + nv_c.x;"));
    CHECK(contains(bounded.source, "nv_mac.w = nv_mulf(nv_a.w, nv_b.w) + nv_c.w;"));
    CHECK(bounded.strict_operations == 0); CHECK(bounded.bounded_operations == 8);
    // The native Cg bank keeps its strict qualification.
    VertexCg cg;
    REQUIRE(build_cg_vertex(program, {}, cg, reason));
    CHECK_FALSE(contains(cg.source, "nv_mulf"));
}

TEST_CASE("GLSL vertex: bounded arithmetic orders dot products and computes only written lanes") {
    auto dot = bounded_mac(MacOp::Dp4, Output::None);
    dot.mac_temp = 2; dot.mac_temp_mask = 4; dot.final = false; // r2.y only
    auto use = bounded_mac(MacOp::Mul, Output::T0);
    use.a.type = RegType::Temp; use.a.index = 2; use.output_mask = 8; // oT0.x only
    VertexGlsl out;
    std::string reason;
    REQUIRE(build_glsl_vertex(Program{{dot, use}}, bounded_limits(), out, reason));
    // Facts section 4: left-to-right products and sums, never GLSL dot().
    CHECK(contains(out.source, "float nv_dot = nv_mulf(nv_a.x, nv_b.x);\n"
                               "nv_dot = nv_dot + nv_mulf(nv_a.y, nv_b.y);\n"
                               "nv_dot = nv_dot + nv_mulf(nv_a.z, nv_b.z);\n"
                               "nv_dot = nv_dot + nv_mulf(nv_a.w, nv_b.w);\n"));
    CHECK(contains(out.source, "nv_mac.x = nv_mulf(nv_a.x, nv_b.x);\n"));
    CHECK_FALSE(contains(out.source, "nv_mac.y = nv_mulf"));
    CHECK(out.bounded_operations == 8); CHECK(out.strict_operations == 0);
}

TEST_CASE("GLSL vertex: bounded arithmetic keeps strict helpers for values that may be nonfinite") {
    // r1.x = rsq(c0.x) may be infinity (rsq(0)); NV2A then needs 0 * inf = 0.
    Instruction root;
    root.ilu = IluOp::Rsq; root.c.type = RegType::Constant; root.mac_temp = 1; root.ilu_temp_mask = 8;
    auto product = bounded_mac(MacOp::Mul, Output::T0);
    product.b.type = RegType::Temp; product.b.index = 1; product.b.swizzle[1] = product.b.swizzle[2] =
        product.b.swizzle[3] = 0;
    VertexGlsl out;
    std::string reason;
    REQUIRE(build_glsl_vertex(Program{{root, product}}, bounded_limits(), out, reason));
    CHECK(contains(out.source, "nv_mac.x = nv_mul(nv_a.x, nv_b.x);"));
    CHECK(out.strict_operations == 4); CHECK(out.bounded_operations == 0);
    // RCC is finite for every non-NaN operand (facts section 4 clamps), so its
    // product with a bounded value is native. Its exponent bound is 64.
    root.ilu = IluOp::Rcc;
    REQUIRE(build_glsl_vertex(Program{{root, product}}, bounded_limits(), out, reason));
    CHECK(contains(out.source, "nv_mac.x = nv_mulf(nv_a.x, nv_b.x);"));
    CHECK(out.strict_operations == 0);
}

TEST_CASE("GLSL vertex: bounded arithmetic tracks overflow through chained products") {
    // Each MUL by a bounded constant adds kBoundedBindingExponent to r0's bound.
    Program program;
    auto first = bounded_mac(MacOp::Mul, Output::None);
    first.mac_temp = 0; first.mac_temp_mask = 8; first.final = false;
    program.code.push_back(first);
    auto again = first;
    again.a.type = RegType::Temp; again.a.index = 0;
    // Bounds 2^48, 2^72, 2^96 and 2^120 are finite, so the first five products
    // have finite operands and are native. The fifth's bound, 2^144, may be
    // infinity: the sixth and seventh products keep the strict zero rule.
    for (int i = 0; i < 5; ++i) program.code.push_back(again);
    auto last = again;
    last.output = Output::T0; last.output_mask = 8; last.mac_temp_mask = 0; last.final = true;
    program.code.push_back(last);
    VertexGlsl out;
    std::string reason;
    static_assert(kBoundedBindingExponent == 24, "test arithmetic assumes 2^24 bindings");
    REQUIRE(build_glsl_vertex(program, bounded_limits(), out, reason));
    CHECK(out.bounded_operations == 5); CHECK(out.strict_operations == 2);
    // A sum with one finite operand cannot meet an opposite infinity, so it is
    // native even when the other operand may have overflowed (never NaN).
    auto add = again;
    add.mac = MacOp::Add; add.c.type = RegType::Constant;
    program.code.back() = add; program.code.back().output = Output::T0; program.code.back().output_mask = 8;
    program.code.back().final = true;
    REQUIRE(build_glsl_vertex(program, bounded_limits(), out, reason));
    CHECK(contains(out.source, "nv_mac.x = nv_a.x + nv_c.x;"));
    CHECK(out.bounded_operations == 6); CHECK(out.strict_operations == 1);
    // Two possibly infinite operands keep the strict opposite-infinity rule.
    program.code.back().c.type = RegType::Temp; program.code.back().c.index = 0;
    REQUIRE(build_glsl_vertex(program, bounded_limits(), out, reason));
    CHECK(contains(out.source, "nv_mac.x = nv_add(nv_a.x, nv_c.x);"));
}

TEST_CASE("GLSL vertex: bounded bindings are finite with magnitude at most 2^24") {
    CHECK(vertex_value_bounded(0.0f)); CHECK(vertex_value_bounded(-0.0f));
    CHECK(vertex_value_bounded(0x1p24f)); CHECK(vertex_value_bounded(-0x1p24f));
    CHECK(vertex_value_bounded(std::numeric_limits<float>::denorm_min()));
    CHECK_FALSE(vertex_value_bounded(std::nextafter(0x1p24f, 1.0e30f)));
    CHECK_FALSE(vertex_value_bounded(-std::nextafter(0x1p24f, 1.0e30f)));
    CHECK_FALSE(vertex_value_bounded(std::numeric_limits<float>::infinity()));
    CHECK_FALSE(vertex_value_bounded(-std::numeric_limits<float>::infinity()));
    CHECK_FALSE(vertex_value_bounded(std::numeric_limits<float>::quiet_NaN()));
    const float values[] = {1, -2, 0x1p24f, 3};
    CHECK(vertex_values_bounded(values, 4));
    float bad[] = {1, -2, std::numeric_limits<float>::quiet_NaN(), 3};
    CHECK_FALSE(vertex_values_bounded(bad, 4));
    CHECK(vertex_values_bounded(bad, 2));
}

TEST_CASE("GLSL vertex: bounded programs clamp NaN-free colours without the NaN test") {
    // oD0 = c0 * v0 (finite), oD1 = rsq(c0.x) (may be infinite, never NaN),
    // oB0 = c0 + rsq(c0.x) - rsq(c0.x) may be NaN (opposite infinities).
    auto d0 = bounded_mac(MacOp::Mul, Output::D0);
    d0.final = false;
    Instruction root;
    root.ilu = IluOp::Rsq; root.c.type = RegType::Constant; root.mac_temp = 1; root.ilu_temp_mask = 8;
    root.output = Output::D1; root.output_mask = 15; root.output_from_ilu = true;
    auto plus = bounded_mac(MacOp::Add, Output::None);
    plus.a.type = RegType::Temp; plus.a.index = 1; plus.c.type = RegType::Temp; plus.c.index = 1;
    plus.c.negate = true; plus.mac_temp = 2; plus.mac_temp_mask = 15; plus.final = false;
    auto back = bounded_mac(MacOp::Mov, Output::B0);
    back.a.type = RegType::Temp; back.a.index = 2;
    VertexGlslLimits limits = bounded_limits();
    limits.auxiliary_outputs = true;
    VertexGlsl out;
    std::string reason;
    REQUIRE(build_glsl_vertex(Program{{d0, root, plus, back}}, limits, out, reason));
    // Facts section 4: NaN becomes one, then [0, 1]. Without NaN, only the clamp.
    CHECK(contains(out.source, "nv_d0 = clamp(nv_d0, 0.0, 1.0);\n"));
    CHECK(contains(out.source, "nv_d1 = clamp(nv_d1, 0.0, 1.0);\n"));
    CHECK(contains(out.source, "nv_b0 = nv_colour4(nv_b0);\n"));
    CHECK(contains(out.source, "nv_b1 = clamp(nv_b1, 0.0, 1.0);\n")); // never written: (0, 0, 0, 1)
    REQUIRE(build_glsl_vertex(Program{{d0, root, plus, back}}, {}, out, reason));
    CHECK(contains(out.source, "nv_d0 = nv_colour4(nv_d0);\n"));
    CHECK_FALSE(contains(out.source, "clamp("));
}

TEST_CASE("GLSL vertex: bounded programs address relative constants without branches") {
    // arl a0.x, v0.x; mov oT0, c[a0.x + 11] (facts section 4: floor, clamp,
    // zero outside c[-96..95]).
    auto arl = bounded_mac(MacOp::Arl, Output::None);
    arl.final = false;
    auto read = bounded_mac(MacOp::Mov, Output::T0);
    read.a.type = RegType::Constant; read.constant_index = 11; read.relative = true;
    VertexGlslLimits limits = bounded_limits();
    limits.relative_constants = true; limits.constants = 192;
    VertexGlsl out, strict;
    std::string reason;
    REQUIRE(build_glsl_vertex(Program{{arl, read}}, limits, out, reason));
    CHECK(contains(out.source, "float nv_a0f = 0.0;\n"));
    CHECK(contains(out.source, "nv_a0f = clamp(floor(nv_a.x), -1000.0, 1000.0);\n"));
    CHECK(contains(out.source, "vec4 nv_a = nv_constant_bounded(nv_a0f + 107.0).xyzw;\n"));
    CHECK(contains(out.source, "vec4 nv_constant_bounded(float nv_index) {"));
    // An ARL operand that may be NaN keeps the NaN-to--1000 select.
    Instruction root;
    root.ilu = IluOp::Rsq; root.c.type = RegType::Constant; root.mac_temp = 1; root.ilu_temp_mask = 8;
    auto plus = bounded_mac(MacOp::Add, Output::None);
    plus.a.type = RegType::Temp; plus.a.index = 1; plus.c.type = RegType::Temp; plus.c.index = 1;
    plus.c.negate = true; plus.mac_temp = 2; plus.mac_temp_mask = 8; plus.final = false;
    auto nan_arl = arl; nan_arl.a.type = RegType::Temp; nan_arl.a.index = 2;
    REQUIRE(build_glsl_vertex(Program{{root, plus, nan_arl, read}}, limits, out, reason));
    CHECK(contains(out.source, "nv_a0f = !(nv_floor >= -1000.0) ? -1000.0 : min(nv_floor, 1000.0);\n"));
    limits.arithmetic = VertexArithmetic::Strict;
    REQUIRE(build_glsl_vertex(Program{{arl, read}}, limits, strict, reason));
    CHECK_FALSE(contains(strict.source, "nv_a0f"));
    CHECK(contains(strict.source, "nv_constant_at(nv_a0 + 107)"));
}

TEST_CASE("Cg vertex: static constants are BUFFER[0] uniforms in ascending slot order under register_buffer") {
    // Three constants named out of order; the declaration order must be the binding order (VertexDrawData::constants()).
    auto first = move_input(0,Output::Pos);
    first.mac = MacOp::Add; first.c.type = RegType::Constant; first.constant_index = 20; // slot 116
    first.final = false;
    auto second = move_input(1,Output::D0);
    second.mac = MacOp::Add; second.c.type = RegType::Constant; second.constant_index = -90; // slot 6
    second.final = false;
    auto third = move_input(2,Output::T0);
    third.mac = MacOp::Add; third.c.type = RegType::Constant; third.constant_index = -37; // slot 59
    VertexCg cg;
    std::string reason;
    REQUIRE(build_cg_vertex(Program{{first,second,third}},{},cg,reason));
    REQUIRE(cg.constants == std::vector<uint8_t>{6,59,116});
    const auto at6 = cg.source.find("uniform float4 nv_constant_6 : BUFFER[0];");
    const auto at59 = cg.source.find("uniform float4 nv_constant_59 : BUFFER[0];");
    const auto at116 = cg.source.find("uniform float4 nv_constant_116 : BUFFER[0];");
    REQUIRE(at6 != std::string::npos); REQUIRE(at59 != std::string::npos); REQUIRE(at116 != std::string::npos);
    CHECK(at6 < at59); CHECK(at59 < at116);
    // One pragma, before the first declaration; psp2cgc reads it when it meets BUFFER[0].
    const auto pragma = cg.source.find("#pragma register_buffer BUFFER[0]\n");
    REQUIRE(pragma != std::string::npos);
    CHECK(pragma < at6);
    CHECK(cg.source.find("#pragma register_buffer", pragma + 1) == std::string::npos);
    // No static default-buffer uniform is left over.
    CHECK(cg.source.find("uniform float4 nv_constant_6;") == std::string::npos);
}

TEST_CASE("Cg vertex: a program with no constants declares no buffer, and the GLSL keeps its plain uniforms") {
    VertexCg cg;
    VertexGlsl glsl;
    std::string reason;
    const Program program{{move_input(3,Output::Pos)}};
    REQUIRE(build_cg_vertex(program,{},cg,reason));
    REQUIRE(build_glsl_vertex(program,{},glsl,reason));
    CHECK(cg.constants.empty());
    CHECK(cg.source.find("BUFFER") == std::string::npos);
    CHECK(cg.source.find("#pragma") == std::string::npos);

    auto with_constant = move_input(3,Output::Pos);
    with_constant.mac = MacOp::Add; with_constant.c.type = RegType::Constant; with_constant.constant_index = -37;
    REQUIRE(build_glsl_vertex(Program{{with_constant}},{},glsl,reason));
    CHECK(glsl.source.find("uniform vec4 nv_constant_59;") != std::string::npos);
    CHECK(glsl.source.find("BUFFER") == std::string::npos);
    CHECK(glsl.source.find("#pragma") == std::string::npos);
}

TEST_CASE("Cg vertex: relative bounded and strict programs both read the memory-buffer array") {
    // The strict program reads the 192 registers; the bounded one a buffer padded with a zero row before and after
    // them (glsl_vertex.cpp padded_constants), register K at row K + 1, its index clamped to the buffer.
    auto ins = move_input(7,Output::Pos);
    ins.mac = MacOp::Mov; ins.a.type = RegType::Constant; ins.constant_index = 4; ins.relative = true;
    VertexCgLimits limits;
    limits.relative_constants = true; limits.constants = 192;
    for (auto arithmetic : {VertexArithmetic::Strict, VertexArithmetic::Bounded}) {
        limits.arithmetic = arithmetic;
        VertexCg cg;
        std::string reason;
        REQUIRE(build_cg_vertex(Program{{ins}},limits,cg,reason));
        const bool strict = arithmetic == VertexArithmetic::Strict;
        CHECK(cg.source.find(strict ? "#pragma memory_buffer BUFFER[0]\nuniform float4 nv_constants[192] : BUFFER[0];"
                                    : "#pragma memory_buffer BUFFER[0]\nuniform float4 nv_constants[194] : BUFFER[0];") !=
              std::string::npos);
        CHECK(cg.source.find(strict ? "nv_constants[safe_index]" : "nv_constants[int(clamp(nv_index, 0.0, 193.0))]") !=
              std::string::npos);
        if (!strict) CHECK(cg.source.find("nv_constant_bounded(nv_a0f + 101.0)") != std::string::npos);   // c[4]: row 101
    }
    // The M16 diagnostic bank's named array (cg_constant_buffer false) is not padded.
    limits.arithmetic = VertexArithmetic::Bounded;
    limits.cg_constant_buffer = false;
    VertexCg named;
    std::string reason;
    REQUIRE(build_cg_vertex(Program{{ins}},limits,named,reason));
    CHECK(named.source.find("uniform float4 nv_constants[192];") != std::string::npos);
    CHECK(named.source.find("nv_constants[int(clamp(nv_index, 0.0, 191.0))]") != std::string::npos);
}
