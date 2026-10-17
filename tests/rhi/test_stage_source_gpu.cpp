#include "combiner_gpu_fixture.h"
#include <algorithm>

namespace {
using namespace rhi;
using Color = std::array<float, 4>;
Color stage_reference(const DrawCall& draw, const combiner_test::PixelInputs& inputs) {
    Color diffuse{}, current{};
    std::copy_n(inputs.diffuse, 4, diffuse.begin()); current = diffuse;
    for (size_t i = 0; i < 2; ++i) {
        const auto& stage = draw.program.stages[i];
        if (stage.color_op == StageOp::Disable) break;
        Color texture{};
        for (size_t channel = 0; channel < 4; ++channel) texture[channel] = inputs.texels[i][channel] / 255.0f;
        const auto argument = [&](StageArg arg) {
            if (arg == StageArg::Texture) return texture;
            if (arg == StageArg::Current) return current;
            return diffuse;
        };
        const auto operate = [&](StageOp op, StageArg arg1, StageArg arg2) {
            const auto first = argument(arg1), second = argument(arg2);
            Color result = current;
            for (size_t channel = 0; channel < 4; ++channel) {
                switch (op) {
                    case StageOp::Disable: break;
                    case StageOp::Modulate: result[channel] = first[channel] * second[channel]; break;
                    case StageOp::SelectArg1: result[channel] = first[channel]; break;
                    case StageOp::SelectArg2: result[channel] = second[channel]; break;
                    case StageOp::BlendTextureAlpha:
                        result[channel] = second[channel] * (1 - texture[3]) + first[channel] * texture[3]; break;
                }
            }
            return result;
        };
        const auto rgb = operate(stage.color_op, stage.color_arg1, stage.color_arg2);
        const auto alpha = operate(stage.alpha_op, stage.alpha_arg1, stage.alpha_arg2);
        current = {rgb[0], rgb[1], rgb[2], alpha[3]};
    }
    for (auto& value : current) value = std::clamp(value, 0.0f, 1.0f);
    const auto alpha = int(std::floor(current[3] * 255 + 0.5f));
    const auto reference = int(std::floor(draw.pixel_uniforms.alpha_ref * 255 + 0.5f));
    bool pass = false;
    switch (draw.program.alpha_test) {
        case CompareFunc::Never: break;
        case CompareFunc::Less: pass = alpha < reference; break;
        case CompareFunc::Equal: pass = alpha == reference; break;
        case CompareFunc::LessEqual: pass = alpha <= reference; break;
        case CompareFunc::Greater: pass = alpha > reference; break;
        case CompareFunc::NotEqual: pass = alpha != reference; break;
        case CompareFunc::GreaterEqual: pass = alpha >= reference; break;
        case CompareFunc::Always: pass = true; break;
    }
    return pass ? current : Color{};
}
void check_rendered(combiner_test::GpuFixture& gpu, const DrawCall& draw, const combiner_test::PixelInputs& inputs) {
    const auto actual = gpu.render(draw, inputs);
    const auto expected = stage_reference(draw, inputs);
    for (size_t channel = 0; channel < 4; ++channel) {
        CAPTURE(channel); CAPTURE(draw.program.alpha_test);
        CHECK(std::abs(int(actual[channel]) - int(std::lround(expected[channel] * 255))) <= 2);
    }
}
// A fresh compile checks both settings of JSRF_GLES2_NONDEPENDENT_READS (spec M16-D2b); `compile` false reuses the
// program the caller compiled last.
void check_stage(combiner_test::GpuFixture& gpu, const DrawCall& draw,
                 const combiner_test::PixelInputs& inputs, bool compile = true) {
    if (!compile) { check_rendered(gpu, draw, inputs); return; }
    for (const bool direct_reads : {false, true}) {
        CAPTURE(direct_reads);
        gpu.compile(draw, true, direct_reads, inputs);
        check_rendered(gpu, draw, inputs);
    }
}
}

TEST_CASE("Stage source GPU: all operations and arguments retain independent RGB and alpha CURRENT") {
    combiner_test::GpuFixture gpu;
    if (!gpu.available) return;
    combiner_test::PixelInputs inputs;
    // Distinct alpha/RGB and a previous texture stage expose simultaneous-read
    // bugs that a single diffuse-only stage would hide (M16-D2a).
    DrawCall draw;
    draw.program.stages[0] = {StageOp::Modulate, StageArg::Texture, StageArg::Diffuse,
                             StageOp::Modulate, StageArg::Texture, StageArg::Diffuse};
    for (int op = 1; op <= 4; ++op) for (int first = 0; first < 3; ++first) for (int second = 0; second < 3; ++second) {
        draw.program.stages[1] = {StageOp(op), StageArg(first), StageArg(second),
                                 StageOp::BlendTextureAlpha, StageArg::Current, StageArg::Diffuse};
        CAPTURE(op); CAPTURE(first); CAPTURE(second);
        check_stage(gpu, draw, inputs);
    }
    for (int op = 0; op <= 4; ++op) for (int first = 0; first < 3; ++first) for (int second = 0; second < 3; ++second) {
        draw.program.stages[1] = {StageOp::Modulate, StageArg::Texture, StageArg::Current,
                                 StageOp(op), StageArg(first), StageArg(second)};
        CAPTURE(op); CAPTURE(first); CAPTURE(second);
        check_stage(gpu, draw, inputs);
    }
    draw.program.stages[0].color_op = StageOp::Disable;
    check_stage(gpu, draw, inputs); // Stage one must not execute after Disable.
    inputs.diffuse[0] = -0.25f; inputs.diffuse[1] = 1.5f;
    check_stage(gpu, draw, inputs); // Clamp remains at the end, including disabled stages.
    draw.program.stages[0] = {StageOp::SelectArg1, StageArg::Diffuse, StageArg::Texture,
                             StageOp::SelectArg1, StageArg::Diffuse, StageArg::Texture};
    draw.program.stages[1] = {StageOp::Modulate, StageArg::Texture, StageArg::Current,
                             StageOp::Modulate, StageArg::Texture, StageArg::Current};
    inputs.diffuse[3] = 1.5f;
    // A first-stage clamp would turn 1.5 * (128/255) into 128/255 instead
    // of 192/255. The alpha channel tests the same ordering independently.
    check_stage(gpu, draw, inputs);
}

TEST_CASE("Stage source GPU: alpha byte boundaries and numeric updates use the same compiled program") {
    combiner_test::GpuFixture gpu;
    if (!gpu.available) return;
    DrawCall draw;
    draw.program.stages[0] = {StageOp::SelectArg1, StageArg::Diffuse, StageArg::Texture,
                             StageOp::SelectArg1, StageArg::Diffuse, StageArg::Texture};
    combiner_test::PixelInputs inputs;
    for (int comparison = 0; comparison < 8; ++comparison) {
        draw.program.alpha_test = CompareFunc(comparison);
        gpu.compile(draw, true);
        for (int reference : {0, 1, 127, 128, 254, 255}) {
            draw.pixel_uniforms.alpha_ref = float(reference) / 255;
            for (float offset : {-0.51f, -0.49f, 0.0f, 0.49f, 0.51f}) {
                inputs.diffuse[3] = std::clamp((float(reference) + offset) / 255, 0.0f, 1.0f);
                CAPTURE(comparison); CAPTURE(reference); CAPTURE(offset);
                check_stage(gpu, draw, inputs, false);
            }
        }
    }
}

TEST_CASE("Stage source GPU: opaque material preserves RGBA with comparison omitted") {
    combiner_test::GpuFixture gpu;
    if (!gpu.available) return;
    DrawCall draw;
    for (int i = 0; i < 2; ++i) {
        const auto second = i ? StageArg::Current : StageArg::Diffuse;
        draw.program.stages[i] = {StageOp::Modulate,StageArg::Texture,second,
                                 StageOp::Modulate,StageArg::Texture,second};
    }
    combiner_test::PixelInputs inputs;
    inputs.diffuse[3] = 1;
    inputs.texels[0][3] = inputs.texels[1][3] = 255;
    for (int reference : {0,1,63,127}) {
        draw.pixel_uniforms.alpha_ref = float(reference) / 255;
        draw.program.alpha_test = CompareFunc::Greater;
        check_stage(gpu,draw,inputs);
        draw.program.alpha_test = CompareFunc::Always;
        check_stage(gpu,draw,inputs);
    }
}
