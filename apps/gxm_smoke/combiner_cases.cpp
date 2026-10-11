#include "combiner_cases.h"
#include <cstring>

namespace gxm_smoke {
// M5 section 2.1: packed A/B/C/D input bytes and AB output bits 4..7.
uint32_t inputs(uint32_t a, uint32_t b, uint32_t c = 0, uint32_t d = 0) {
    return a << 24 | b << 16 | c << 8 | d;
}
Case base() {
    Case test;
    auto& config = test.config;
    config.stage_count = 1;
    config.rgb_inputs[0] = inputs(cb::kV0, 0x20); // UNSIGNED_INVERT ZERO is one.
    config.rgb_outputs[0] = cb::kR0 << 4;
    config.alpha_inputs[0] = inputs(cb::kV0 | 16, 0x30);
    config.alpha_outputs[0] = cb::kR0 << 4;
    config.final_abcd = inputs(cb::kC0, cb::kR0, cb::kZero, cb::kC1);
    config.final_efg = inputs(0, 0, cb::kR0 | 16);
    config.final_c0 = config.final_c1 = {.5f, .5f, .5f, .5f};
    return test;
}
void copy(float* to, const cb::Vec4& from) {
    to[0] = from.r;
    to[1] = from.g;
    to[2] = from.b;
    to[3] = from.a;
}
rhi::DrawCall combiner_draw(const Case& test) {
    rhi::DrawCall draw;
    draw.program.combiners = test.combiners;
    // M3b R8: the fixture supplies each stage's final coordinates in its own
    // set, matching xd3d8 and the CPU sampling reference in combiner_checks.
    draw.program.tex_source[1] = rhi::TexSource::UV1;
    draw.program.alpha_test = test.alpha;
    draw.pixel_uniforms.alpha_ref = .5f;
    draw.program.stages[0] = test.stages[0];
    draw.program.stages[1] = test.stages[1];
    const auto& config = test.config;
    auto& uniform = draw.combiner;
    uniform.stage_count = config.stage_count;
    uniform.flags = (config.mux_msb ? uint32_t(rhi::kCombinerMuxMsb) : 0) |
                    (config.unique_c0 ? uint32_t(rhi::kCombinerUniqueC0) : 0) |
                    (config.unique_c1 ? uint32_t(rhi::kCombinerUniqueC1) : 0) |
                    (config.specular_enable ? uint32_t(rhi::kCombinerSpecular) : 0) | config.input_texture;
    std::memcpy(uniform.rgb_inputs, config.rgb_inputs, sizeof uniform.rgb_inputs);
    std::memcpy(uniform.rgb_outputs, config.rgb_outputs, sizeof uniform.rgb_outputs);
    std::memcpy(uniform.alpha_inputs, config.alpha_inputs, sizeof uniform.alpha_inputs);
    std::memcpy(uniform.alpha_outputs, config.alpha_outputs, sizeof uniform.alpha_outputs);
    std::memcpy(uniform.bump, config.bump, sizeof uniform.bump);
    for (unsigned i = 0; i < 8; ++i) {
        copy(uniform.c0[i], config.c0[i]);
        copy(uniform.c1[i], config.c1[i]);
    }
    copy(uniform.final_c0, config.final_c0);
    copy(uniform.final_c1, config.final_c1);
    copy(uniform.fog_color, config.fog_color);
    uniform.final_abcd = config.final_abcd;
    uniform.final_efg = config.final_efg;
    for (unsigned stage = 0; stage < 4; ++stage) {
        const auto mode = cb::texture_mode(config.texture_modes, int(stage));
        uniform.texture_modes[stage] = mode;
        if (mode == cb::kModeProject2D || mode == cb::kModeProject3D || mode == cb::kModeBumpEnvMap)
            draw.program.combiner_textures |= uint8_t(1u << stage);
    }
    return draw;
}
Case dependent_eight() {
    // Eight observable dependent stages; unlike the overwrite timing case,
    // each stage reads its predecessor and changes the final result.
    auto chain = base();
    chain.config.stage_count = 8;
    chain.config.unique_c0 = chain.config.unique_c1 = true;
    for (unsigned i = 1; i < 8; ++i) {
        chain.config.rgb_inputs[i] = inputs(cb::kR0, cb::kC0, cb::kC1, 0x20);
        chain.config.rgb_outputs[i] = cb::kR0 << 8;
        chain.config.alpha_inputs[i] = inputs(cb::kR0 | 16, cb::kC0 | 16, cb::kC1 | 16, 0x30);
        chain.config.alpha_outputs[i] = cb::kR0 << 8;
        chain.config.c0[i] = {.5f, .6f, .7f, .8f};
        chain.config.c1[i] = {.025f * i, .01f * i, .02f * i, .015f * i};
    }
    return chain;
}
std::vector<Case> combiner_cases() {
    std::vector<Case> cases;
    for (unsigned mapping = 0; mapping < 8; ++mapping) {
        auto test = base();
        test.config.rgb_inputs[0] = inputs(cb::kV0 | (mapping << 5), 0x20);
        test.config.alpha_inputs[0] = inputs(cb::kV0 | 16 | (mapping << 5), 0x30);
        cases.push_back(test);
    }
    for (unsigned mapping = 0; mapping < 8; ++mapping) {
        auto test = base();
        test.config.rgb_outputs[0] |= mapping << 15;
        test.config.alpha_outputs[0] |= mapping << 15;
        cases.push_back(test);
    }
    for (unsigned flags = 0; flags < 8; ++flags) {
        auto test = base();
        test.config.rgb_inputs[0] = inputs(cb::kV0, cb::kV1, cb::kV1, 0x20);
        test.config.rgb_outputs[0] = (cb::kR0 << 8) | (flags << 12);
        cases.push_back(test);
    }
    for (unsigned blue = 0; blue < 4; ++blue) {
        auto test = base();
        test.config.rgb_inputs[0] = inputs(cb::kV0, 0x20, cb::kV1, 0x20);
        test.config.rgb_outputs[0] = (cb::kR0 << 4) | cb::kR0 | (blue << 18);
        test.config.alpha_outputs[0] = 0;
        cases.push_back(test);
    }
    for (unsigned count = 0; count <= 8; ++count)
        for (unsigned unique = 0; unique < 4; ++unique) {
            auto test = base();
            auto& cfg = test.config;
            cfg.stage_count = count;
            cfg.unique_c0 = (unique & 1) != 0;
            cfg.unique_c1 = (unique & 2) != 0;
            for (unsigned stage = 0; stage < 8; ++stage) {
                cfg.c0[stage] = {.025f * (stage + 1), .05f, .1f, .2f};
                cfg.c1[stage] = {.2f, .01f * (stage + 1), .1f, .5f};
                cfg.rgb_inputs[stage] = inputs(cb::kC0, 0x20, cb::kC1, 0x20);
                cfg.rgb_outputs[stage] = cb::kR0 << 8;
            }
            cases.push_back(test);
        }
    for (unsigned flags = 0; flags < 8; ++flags) {
        auto test = base();
        test.config.final_abcd = inputs(cb::kC0, cb::kV1R0Sum, cb::kEFProd, cb::kC1);
        test.config.final_efg = inputs(cb::kV0, cb::kV1, cb::kR0 | 16, flags << 5);
        cases.push_back(test);
    }
    for (unsigned stage = 0; stage < 4; ++stage)
        for (auto mode : {cb::kModeNone, cb::kModeProject2D, cb::kModeProject3D, cb::kModePassThru,
                          cb::kModeBumpEnvMap}) {
            auto test = base();
            auto& cfg = test.config;
            cfg.texture_modes = uint32_t(mode) << (stage * 5);
            if (mode == cb::kModeBumpEnvMap)
                for (unsigned previous = 0; previous < stage; ++previous)
                    cfg.texture_modes |= cb::kModeProject2D << (previous * 5);
            cfg.rgb_inputs[0] = inputs(cb::kT0 + stage, 0x20);
            cfg.alpha_inputs[0] = inputs((cb::kT0 + stage) | 16, 0x30);
            cfg.bump[stage][0] = .35f;
            cfg.bump[stage][1] = -.2f;
            cfg.bump[stage][2] = .1f;
            cfg.bump[stage][3] = .25f;
            cfg.input_texture = (1u << 16) | (2u << 20);
            cases.push_back(test);
        }
    for (unsigned alpha = 0; alpha < 8; ++alpha) {
        auto test = base();
        test.alpha = rhi::CompareFunc(alpha);
        cases.push_back(test);
    }
    for (auto operation : {rhi::StageOp::Modulate, rhi::StageOp::SelectArg1, rhi::StageOp::SelectArg2,
                           rhi::StageOp::BlendTextureAlpha}) {
        auto test = base();
        test.combiners = false;
        test.config.texture_modes = cb::kModeProject2D | (cb::kModeProject2D << 5);
        test.stages[0] = {rhi::StageOp::Modulate, rhi::StageArg::Texture, rhi::StageArg::Diffuse,
                          rhi::StageOp::Modulate, rhi::StageArg::Texture, rhi::StageArg::Diffuse};
        test.stages[1] = {operation, rhi::StageArg::Texture, rhi::StageArg::Current,
                          operation, rhi::StageArg::Texture, rhi::StageArg::Current};
        cases.push_back(test);
    }
    {
        auto test = base();
        test.diffuse = {-.25f, 1.25f, -.5f, .5f};
        test.config.rgb_inputs[0] = inputs(cb::kV0 | (6u << 5), 0x20);
        cases.push_back(test);
    }
    for (unsigned reg = 0; reg < 16; ++reg) {
        auto test = base();
        test.config.c0[0] = {.2f, .3f, .4f, .6f};
        test.config.c1[0] = {.7f, .6f, .5f, .2f};
        test.config.fog_color = {.15f, .35f, .55f, .9f};
        test.config.texture_modes = cb::kModePassThru | (cb::kModePassThru << 5) | (cb::kModePassThru << 10) |
                                    (cb::kModePassThru << 15);
        test.config.rgb_inputs[0] = inputs(reg, 0x20);
        test.config.alpha_inputs[0] = inputs(reg | 16, 0x30);
        cases.push_back(test);
        // Read-only/reserved destinations drop writes; mutable registers
        // remain observable through the final combiner (M5 section 2.1).
        test.config.rgb_inputs[0] = inputs(cb::kV0, 0x20);
        test.config.alpha_inputs[0] = inputs(cb::kV0 | 16, 0x30);
        test.config.rgb_outputs[0] = reg << 4;
        test.config.alpha_outputs[0] = reg << 4;
        test.config.final_abcd = inputs(cb::kC0, reg, cb::kZero, cb::kC1);
        test.config.final_efg = inputs(cb::kV0, cb::kV1, reg | 16);
        cases.push_back(test);
    }
    for (bool msb : {false, true})
        for (float alpha : {0.0f, 1.0f / 255, 127.0f / 255, 128.0f / 255, 254.0f / 255, 1.0f}) {
            auto test = base();
            test.config.stage_count = 2;
            test.diffuse.a = alpha;
            test.config.mux_msb = msb;
            test.config.rgb_inputs[1] = inputs(cb::kV0, 0x20, cb::kV1, 0x20);
            test.config.alpha_inputs[1] = inputs(cb::kV0 | 16, 0x30, cb::kV1 | 16, 0x30);
            test.config.rgb_outputs[1] = test.config.alpha_outputs[1] = (cb::kR0 << 8) | (4u << 12);
            cases.push_back(test);
        }
    for (bool specular : {false, true}) {
        auto test = base();
        test.config.final_abcd = test.config.final_efg = 0;
        test.config.specular_enable = specular;
        cases.push_back(test);
    }
    for (unsigned blue = 1; blue < 4; ++blue) {
        auto test = base();
        test.config.rgb_inputs[0] = inputs(cb::kV0, 0x20, cb::kV1, 0x20);
        test.config.rgb_outputs[0] = cb::kR0 | (cb::kR0 << 4) | (cb::kR0 << 8) | (blue << 18);
        test.config.alpha_inputs[0] = inputs(cb::kV0 | 16, 0x30, cb::kV1 | 16, 0x30);
        test.config.alpha_outputs[0] = cb::kR0 | (cb::kR0 << 4) | (cb::kR0 << 8);
        cases.push_back(test);
    }
    cases.push_back(dependent_eight());
    // Same structural key, different live values: cached programs must not
    // bake final constants into their code or reuse a prior uniform buffer.
    for (unsigned i = 0; i < 4; ++i) {
        auto test = base();
        test.config.final_c0 = {.1f * i, .2f, .3f, .4f};
        test.config.final_c1 = {.1f, .05f * i, .025f, .1f};
        cases.push_back(test);
    }
    return cases;
}
} // namespace gxm_smoke
