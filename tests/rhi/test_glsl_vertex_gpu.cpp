#include "vertex_gpu_fixture.h"
#include <xshader/vertex_domain.h>
#include <limits>
#include <cstring>

#if defined(__vita__)
TEST_CASE("GLSL vertex GPU: Vita RCC signed zero and finite clamp endpoints") {
    vertex_test::GpuFixture gpu;
    REQUIRE(gpu.available);
    // M3b facts §4 RCC: map +/-2^64 to distinct endpoints without overflow
    // in the observing expression. Match the strict production vertex profile.
    gpu.encode_scale = 0x1p-65f;
    xshader::Instruction ins; ins.ilu = xshader::IluOp::Rcc;
    ins.output = xshader::Output::T0; ins.output_mask = 15;
    ins.output_from_ilu = true; ins.final = true;
    for (auto type : {xshader::RegType::Input,xshader::RegType::Constant}) {
        ins.c.type = type;
        for (bool negate : {false,true}) {
            ins.c.negate = negate;
            for (float value : {0.0f,-0.0f,0x1p-64f,-0x1p-64f,
                std::numeric_limits<float>::min(),-std::numeric_limits<float>::min()}) {
                CAPTURE(type); CAPTURE(negate); CAPTURE(value);
                for (auto& lane : gpu.inputs.v[0]) lane = value;
                for (auto& lane : gpu.constants[96]) lane = value;
                gpu.check(xshader::Program{{ins}},xshader::Output::T0);
            }
        }
    }
    gpu.encode_scale = 0x1p63f; // amplify +/-2^-64; both signs must remain visible
    for (float value : {0x1p62f,-0x1p62f,0x1p64f,-0x1p64f,
        std::numeric_limits<float>::max(),-std::numeric_limits<float>::max()}) {
        ins.c.type = xshader::RegType::Input; ins.c.negate = false;
        for (auto& lane : gpu.inputs.v[0]) lane = value;
        gpu.check(xshader::Program{{ins}},xshader::Output::T0);
    }
}
#endif

namespace {
using namespace xshader;
Instruction instruction(MacOp mac, Output output) {
    Instruction ins;
    ins.mac = mac; ins.output = output; ins.output_mask = 15; ins.final = true;
    ins.a.type = RegType::Input; ins.b.type = RegType::Constant; ins.c.type = RegType::Constant;
    return ins;
}
}

TEST_CASE("GLSL vertex GPU: reset and every implemented MAC match run") {
    vertex_test::GpuFixture gpu;
    if (!gpu.available) return;
    Instruction reset; reset.final = true;
    for (auto output : {Output::Pos, Output::D0, Output::D1, Output::Fog, Output::T0, Output::T3})
        gpu.check(Program{{reset}}, output);
    const float values[] = {-0.75f, 0.25f, 0.5f, 1};
    const float constants[] = {0.4f, -0.3f, 0.6f, 0.8f};
    for (int lane = 0; lane < 4; ++lane) { gpu.inputs.v[0][lane] = values[lane]; gpu.constants[96][lane] = constants[lane]; }
    for (auto op : {MacOp::Mov, MacOp::Mul, MacOp::Add, MacOp::Mad, MacOp::Dp3, MacOp::Dp4,
                   MacOp::Min, MacOp::Max, MacOp::Slt, MacOp::Sge}) {
        CAPTURE(op);
        gpu.check(Program{{instruction(op, Output::T0)}}, Output::T0);
    }
}

TEST_CASE("GLSL vertex GPU: dual issue masks r12 fog and swizzles match run") {
    vertex_test::GpuFixture gpu;
    if (!gpu.available) return;
    for (int lane = 0; lane < 4; ++lane) { gpu.inputs.v[0][lane] = (lane + 1) * 0.125f; gpu.constants[96][lane] = (4 - lane) * 0.25f; }
    for (uint8_t mask : {uint8_t(1), uint8_t(6), uint8_t(8), uint8_t(15)}) {
        CAPTURE(mask);
        auto first = instruction(MacOp::Mov, Output::None);
        first.mac_temp = 1; first.mac_temp_mask = 15; first.final = false;
        auto paired = instruction(MacOp::Mad, Output::Pos);
        paired.a.type = RegType::Temp; paired.a.index = 1;
        paired.c.type = RegType::Temp; paired.c.index = 1;
        paired.mac_temp = 1; paired.mac_temp_mask = mask; paired.ilu_temp_mask = mask;
        paired.ilu = IluOp::Mov; paired.output_mask = mask; paired.final = false;
        auto last = instruction(MacOp::Mov, Output::T0);
        last.a.type = RegType::Temp; last.a.index = 1;
        Program program{{first, paired, last}};
        gpu.check(program, Output::T0);
        gpu.check(program, Output::Pos);
        paired.mac_temp = 12; paired.output = Output::Fog; paired.output_from_ilu = true;
        last.a.index = 12; program.code = {first, paired, last};
        gpu.check(program, Output::T0);
        gpu.check(program, Output::Fog);
    }
    for (uint8_t rotation = 0; rotation < 4; ++rotation) {
        auto ins = instruction(MacOp::Mov, Output::D0);
        for (uint8_t lane = 0; lane < 4; ++lane) ins.a.swizzle[lane] = uint8_t((lane + rotation) % 4);
        ins.a.negate = true;
        gpu.check(Program{{ins}}, Output::D0);
    }
}

TEST_CASE("GLSL vertex GPU: numeric bindings change without compilation and missing inputs are zero") {
    vertex_test::GpuFixture gpu;
    if (!gpu.available) return;
    auto ins = instruction(MacOp::Mad, Output::T2);
    ins.input_index = 15; ins.constant_index = 95;
    for (int lane = 0; lane < 4; ++lane) { gpu.inputs.v[15][lane] = 0.5f; gpu.constants[191][lane] = 0.25f; }
    Program program{{ins}};
    gpu.check(program, Output::T2);
    for (int lane = 0; lane < 4; ++lane) { gpu.inputs.v[15][lane] = 0.75f; gpu.constants[191][lane] = 0.5f; }
    gpu.check_current(program, Output::T2);
    gpu.limits.declared_inputs = 0;
    gpu.check(program, Output::T2);
}

TEST_CASE("GLSL vertex GPU: point size and back colors retain resets masks clamping and paired results") {
    vertex_test::GpuFixture gpu;
    if (!gpu.available) return;
    Instruction reset; reset.final = true;
    for (auto output : {Output::Pts, Output::B0, Output::B1}) gpu.check(Program{{reset}}, output);
    const float values[] = {-.25f, .375f, 1.5f, 2};
    for (unsigned c = 0; c < 4; ++c) gpu.inputs.v[0][c] = values[c];
    for (auto output : {Output::Pts, Output::B0, Output::B1}) {
        CAPTURE(output);
        for (uint8_t mask = 1; mask < 16; ++mask) {
            CAPTURE(mask);
            auto ins = instruction(MacOp::Mov, output); ins.output_mask = mask;
            gpu.check(Program{{ins}}, output);
        }
        auto first = instruction(MacOp::Mov, output); first.output_mask = 6; first.final = false;
        auto paired = instruction(MacOp::Mad, output); paired.output_mask = 9;
        paired.ilu = IluOp::Mov; paired.c.type = RegType::Input;
        paired.c.swizzle[0] = 3; paired.c.swizzle[3] = 0; paired.output_from_ilu = true;
        gpu.check(Program{{first, paired}}, output);
    }
    // Ordinary outputs remain observable from the extended entry too.
    gpu.check(Program{{instruction(MacOp::Mov, Output::D0)}}, Output::D0);
    gpu.check(Program{{instruction(MacOp::Mov, Output::T3)}}, Output::T3);
}

TEST_CASE("GLSL vertex GPU: finite-binding NaN intermediates execute on GPU") {
    vertex_test::GpuFixture gpu;
    if (!gpu.available) return;
    Instruction reciprocal;
    reciprocal.ilu = IluOp::Rcp; reciprocal.c.type = RegType::Constant;
    reciprocal.mac_temp = 0; reciprocal.ilu_temp_mask = 15;
    auto nan = instruction(MacOp::Add, Output::B0);
    nan.a.type = nan.c.type = RegType::Temp; nan.a.index = nan.c.index = 0; nan.c.negate = true;
    // Previously hidden by admission: verify the actual shader, including
    // a raw NaN output before color clamping, against explicit CPU execution.
    VertexInputRanges inputs{};
    VertexConstantRanges ranges{};
    float constants[192][4]{};
    VertexIn input;
    std::string reason;
    for (auto output : {Output::B0,Output::B1,Output::Pts}) {
        CAPTURE(output);
        nan.output = output;
        Program program{{reciprocal,nan}};
        gpu.check(program,output,output == Output::Pts);
        CHECK_FALSE(vertex_intermediates_supported(program,inputs,ranges,reason));
        CHECK(reason == "vertex intermediate range requires CPU fallback at instruction 0");
        // Output registers cannot be sources (facts section 3); alias the
        // selected auxiliary output onto its identical CPU-visible class.
        program.code.back().output = output == Output::Pts ? Output::T0 : Output::D0;
        VertexOut result;
        const char* unsupported = nullptr;
        REQUIRE(run(program,constants,input,result,&unsupported));
        for (unsigned lane = 0; lane < 4; ++lane) {
            if (output == Output::Pts) CHECK(std::isnan(result.t[0][lane]));
            else CHECK(result.d0[lane] == 1);
        }
    }
}

TEST_CASE("GLSL vertex GPU: DPH DST RCP EXP LOG and LIT match the reference") {
    vertex_test::GpuFixture gpu;
    if (!gpu.available) return;
    const float inputs[] = {.25f, -.5f, .75f, 3};
    const float constants[] = {.5f, 2, -.25f, .75f};
    for (unsigned c = 0; c < 4; ++c) { gpu.inputs.v[0][c] = inputs[c]; gpu.constants[96][c] = constants[c]; }
    for (auto op : {MacOp::Dph, MacOp::Dst})
        gpu.check(Program{{instruction(op, Output::T0)}}, Output::T0);
    Instruction ins;
    ins.c.type = RegType::Constant;
    ins.output = Output::T1; ins.output_mask = 15; ins.output_from_ilu = true; ins.final = true;
    for (auto op : {IluOp::Rcp, IluOp::Exp, IluOp::Log}) {
        ins.ilu = op;
        for (float value : {-3.5f, -.75f, .25f, .75f, 1.5f, 3.0f}) {
            CAPTURE(op); CAPTURE(value);
            gpu.constants[96][1] = value;
            for (auto& component : ins.c.swizzle) component = 1;
            gpu.check(Program{{ins}}, Output::T1);
        }
    }
    ins.ilu = IluOp::Lit;
    for (uint8_t c = 0; c < 4; ++c) ins.c.swizzle[c] = c;
    for (float diffuse : {-1.0f, 0.0f, .5f}) for (float base : {0.0f, .25f, 1.0f})
        for (float power : {-2.0f, 0.0f, 2.0f}) {
            CAPTURE(diffuse); CAPTURE(base); CAPTURE(power);
            gpu.constants[96][0] = diffuse; gpu.constants[96][1] = base; gpu.constants[96][3] = power;
            gpu.check(Program{{ins}}, Output::T1);
        }
}

TEST_CASE("GLSL vertex GPU: LOG exact exponent survives approximate logarithm boundaries") {
    vertex_test::GpuFixture gpu;
    if (!gpu.available) return;
    Instruction ins;
    ins.ilu = IluOp::Log; ins.c.type = RegType::Constant;
    ins.output = Output::T0; ins.output_mask = 15; ins.output_from_ilu = true; ins.final = true;
    gpu.encode_scale = .125f;
    for (float value : {std::nextafter(1.0f, 0.0f), 1.0f, std::nextafter(1.0f, 2.0f),
                       std::nextafter(2.0f, 1.0f), 2.0f, std::nextafter(2.0f, 3.0f)}) {
        CAPTURE(value);
        gpu.constants[96][0] = value;
        gpu.check(Program{{ins}}, Output::T0);
    }
}

TEST_CASE("GLSL vertex GPU: zero nonfinite colours RCC and RSQ match run") {
    vertex_test::GpuFixture gpu;
    if (!gpu.available) return;
    const float inf = std::numeric_limits<float>::infinity();
    const float nan = std::numeric_limits<float>::quiet_NaN();
    gpu.inputs.v[0][0] = 0; gpu.inputs.v[0][1] = -0.0f; gpu.inputs.v[0][2] = 0; gpu.inputs.v[0][3] = 0;
    gpu.constants[96][0] = inf; gpu.constants[96][1] = -inf; gpu.constants[96][2] = nan; gpu.constants[96][3] = 2;
    gpu.check(Program{{instruction(MacOp::Mul, Output::T0)}}, Output::T0);
    for (int lane = 0; lane < 4; ++lane) gpu.inputs.v[0][lane] = nan;
    gpu.check(Program{{instruction(MacOp::Mov, Output::D0)}}, Output::D0);
    for (auto op : {MacOp::Min, MacOp::Max, MacOp::Slt, MacOp::Sge}) {
        for (bool first_nan : {false, true}) {
            CAPTURE(op); CAPTURE(first_nan);
            for (int lane = 0; lane < 4; ++lane) {
                gpu.inputs.v[0][lane] = first_nan ? nan : 0.25f;
                gpu.constants[96][lane] = first_nan ? 0.25f : nan;
            }
            gpu.check(Program{{instruction(op, Output::T0)}}, Output::T0, true);
        }
    }
    for (auto op : {IluOp::Rcc, IluOp::Rsq}) {
        for (float value : {0.0f, -0.0f, 0.25f, -4.0f, inf, -inf, nan}) {
            CAPTURE(op); CAPTURE(value);
            Instruction ins; ins.ilu = op; ins.c.type = RegType::Constant;
            ins.output = Output::T1; ins.output_mask = 15; ins.output_from_ilu = true; ins.final = true;
            gpu.constants[96][0] = value;
            gpu.check(Program{{ins}}, Output::T1, std::isnan(value));
        }
    }
}

TEST_CASE("GLSL vertex GPU: RCC small signs and normal limits remain observable") {
    vertex_test::GpuFixture gpu;
    if (!gpu.available) return;
    // Amplify results before interpolation/8-bit quantization; ordinary
    // encoding would make both tiny RCC signs and flushed inputs look equal.
    gpu.encode_scale = 18446744073709551616.0f; // 2^64, facts §4 RCC bounds
    Instruction ins; ins.ilu = IluOp::Rcc; ins.c.type = RegType::Constant;
    ins.output = Output::T1; ins.output_mask = 15; ins.output_from_ilu = true; ins.final = true;
    for (float value : {std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity(),
                       std::numeric_limits<float>::max(), -std::numeric_limits<float>::max()}) {
        CAPTURE(value);
        gpu.constants[96][0] = value;
        gpu.check(Program{{ins}}, Output::T1);
    }
    gpu.encode_scale = 1.0e38f;
    for (float value : {std::numeric_limits<float>::min(), -std::numeric_limits<float>::min()}) {
        CAPTURE(value);
        for (float& lane : gpu.inputs.v[0]) lane = value;
        gpu.check(Program{{instruction(MacOp::Mov, Output::T0)}}, Output::T0);
    }
}

TEST_CASE("GLSL vertex GPU: subnormal input uses the exact CPU fallback") {
    // The initial forced-GPU probe of these two values failed by 127/128
    // RGBA8 levels. Admission now explicitly rejects them, never silently
    // flushes them or changes the existing 2/255 GPU tolerance (M16-D3).
    Program program{{instruction(MacOp::Mov, Output::T0)}};
    VertexGlsl lowered;
    std::string reason;
    REQUIRE(build_glsl_vertex(program, {}, lowered, reason));
    float constants[192][4]{};
    VertexIn in;
    for (float value : {std::numeric_limits<float>::min() * 0.5f, -std::numeric_limits<float>::min() * 0.5f}) {
        in.v[0][0] = value;
        CHECK_FALSE(glsl_vertex_data_supported(lowered, constants, in, reason));
        CHECK(reason == "exceptional vertex input requires CPU fallback");
        VertexOut out;
        REQUIRE(run(program, constants, in, out, nullptr));
        uint32_t actual_bits = 0, expected_bits = 0;
        std::memcpy(&actual_bits, &out.t[0][0], sizeof actual_bits);
        std::memcpy(&expected_bits, &value, sizeof expected_bits);
        CHECK(actual_bits == expected_bits);
    }
}

TEST_CASE("GLSL vertex GPU: overflowing input magnitudes use the exact CPU fallback") {
    VertexIn inputs;
    float constants[192][4]{};
    for (float& value : inputs.v[0]) value = 1.0e30f;
    for (float& value : constants[96]) value = 1.0e30f;
    auto overflow = instruction(MacOp::Mul, Output::None);
    overflow.mac_temp = 0; overflow.mac_temp_mask = 15; overflow.final = false;
    auto product = instruction(MacOp::Mul, Output::T0);
    product.a.type = RegType::Temp; product.a.index = 0;
    product.constant_index = 1; // all-zero second constant
    VertexGlsl lowered;
    std::string reason;
    Program program{{overflow, product}};
    REQUIRE(build_glsl_vertex(program, {}, lowered, reason));
    CHECK_FALSE(glsl_vertex_data_supported(lowered, constants, inputs, reason));
    CHECK(reason == "vertex input magnitude requires CPU fallback");
    VertexOut out;
    REQUIRE(run(program, constants, inputs, out, nullptr));
    for (float value : out.t[0]) CHECK(value == 0.0f);
    auto invalid = instruction(MacOp::Add, Output::D0);
    invalid.a.type = RegType::Temp; invalid.a.index = 0;
    invalid.c.type = RegType::Temp; invalid.c.index = 0; invalid.c.negate = true;
    program.code = {overflow, invalid};
    REQUIRE(build_glsl_vertex(program, {}, lowered, reason));
    CHECK_FALSE(glsl_vertex_data_supported(lowered, constants, inputs, reason));
    REQUIRE(run(program, constants, inputs, out, nullptr));
    for (float value : out.d0) CHECK(value == 1.0f);
}
