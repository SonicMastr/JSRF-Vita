#include "combiner_gpu_fixture.h"

namespace {
using namespace rhi;
using namespace combiner_test;

DrawCall diffuse_draw() {
    DrawCall draw;
    draw.program.combiners = true;
    draw.combiner.stage_count = 1;
    draw.combiner.rgb_inputs[0] = 0x04200000; // V0 times inverted ZERO (=1)
    draw.combiner.rgb_outputs[0] = 0x00000C00;
    draw.combiner.alpha_inputs[0] = 0x14200000;
    draw.combiner.alpha_outputs[0] = 0x00000C00;
    return draw;
}
}

TEST_CASE("combiner source GPU: all mappings and registers match the CPU reference") {
    GpuFixture gpu;
    if (!gpu.available) return;
    for (uint32_t reg : {0u, 1u, 2u, 3u, 4u, 5u, 8u, 9u, 10u, 11u, 12u, 13u, 14u, 15u}) {
        for (uint32_t mapping = 0; mapping < 8; ++mapping) {
            CAPTURE(reg); CAPTURE(mapping);
            auto draw = diffuse_draw();
            draw.combiner.texture_modes[0] = 4; draw.combiner.texture_modes[1] = 4;
            draw.combiner.texture_modes[2] = 4; draw.combiner.texture_modes[3] = 4;
            draw.combiner.rgb_inputs[0] = ((reg | mapping * 32) << 24) | 0x00200000;
            draw.combiner.alpha_inputs[0] = ((reg | 16 | mapping * 32) << 24) | 0x00200000;
            const float constant0[4] = {0.4f, 0.8f, 0.2f, 0.6f};
            const float constant1[4] = {0.9f, 0.3f, 0.7f, 0.1f};
            std::memcpy(draw.combiner.c0[0], constant0, sizeof constant0);
            std::memcpy(draw.combiner.c1[0], constant1, sizeof constant1);
            std::memcpy(draw.combiner.fog_color, constant1, sizeof constant1);
            gpu.check(draw);
        }
    }
}

TEST_CASE("combiner source GPU: simultaneous sources and repeated destinations retain ordered writes") {
    GpuFixture gpu;
    if (!gpu.available) return;
    for (uint32_t mapping = 0; mapping < 8; ++mapping) {
        auto draw = diffuse_draw();
        draw.combiner.stage_count = 2;
        draw.combiner.rgb_inputs[1] = 0x0C200520; // old R0 and V1
        draw.combiner.alpha_inputs[1] = 0x1C201520;
        // AB, CD and sum all write R0; blue-to-alpha is subsequently
        // overwritten by the alpha half. All reads must precede every write.
        draw.combiner.rgb_outputs[1] = 0x00000CCC | (((mapping << 3) | 192u) << 12);
        draw.combiner.alpha_outputs[1] = 0x00000CCC | ((mapping << 3) << 12);
        gpu.check(draw);
    }
    for (uint32_t dot_flags = 0; dot_flags < 4; ++dot_flags) {
        auto draw = diffuse_draw();
        draw.combiner.rgb_inputs[0] = 0x04050405;
        draw.combiner.rgb_outputs[0] |= dot_flags << 12;
        gpu.check(draw);
    }
}

TEST_CASE("combiner source GPU: projective coordinates bump selectors and initial R0 alpha") {
    GpuFixture gpu;
    if (!gpu.available) return;
    PixelInputs inputs;
    inputs.texture_size = 2;
    for (uint32_t stage = 0; stage < 4; ++stage) {
        for (uint32_t texel = 0; texel < 4; ++texel) {
            for (uint32_t channel = 0; channel < 4; ++channel)
                inputs.patterns[stage][texel * 4 + channel] = uint8_t(23 + stage * 17 + texel * 39 + channel * 11);
        }
    }
    for (float w : {0.0f, 0.5f, 2.0f}) {
        for (uint32_t mode : {1u, 2u}) {
            auto draw = diffuse_draw();
            draw.combiner.texture_modes[0] = mode; draw.program.combiner_textures = 1;
            draw.combiner.rgb_inputs[0] = 0x08200000; draw.combiner.alpha_inputs[0] = 0x18200000;
            inputs.uv[0][3] = w;
            gpu.check(draw, inputs);
        }
    }
    inputs.uv[0][3] = 1;
    for (uint32_t input2 : {0u, 1u}) {
        for (uint32_t input3 : {0u, 1u, 2u}) {
            for (uint32_t output_stage : {1u, 2u, 3u}) {
                auto draw = diffuse_draw();
                draw.program.combiner_textures = 15;
                draw.combiner.texture_modes[0] = 1;
                draw.combiner.flags = (input2 << 16) | (input3 << 20);
                for (int stage = 1; stage < 4; ++stage) {
                    draw.combiner.texture_modes[stage] = 6;
                    draw.combiner.bump[stage][0] = 0.3f; draw.combiner.bump[stage][1] = -0.4f;
                    draw.combiner.bump[stage][2] = -0.2f; draw.combiner.bump[stage][3] = 0.25f;
                }
                draw.combiner.rgb_inputs[0] = ((8u + output_stage) << 24) | 0x00200000;
                draw.combiner.alpha_inputs[0] = ((24u + output_stage) << 24) | 0x00200000;
                gpu.check(draw, inputs);
            }
        }
    }
    for (uint32_t mode : {0u, 1u, 4u}) {
        for (uint8_t present : {uint8_t(0), uint8_t(1)}) {
            DrawCall draw;
            draw.program.combiner_textures = present;
            draw.combiner.texture_modes[0] = mode;
            gpu.check(draw, inputs); // No stages: initial R0 alpha survives to the final fallback.
        }
    }
}

TEST_CASE("combiner source GPU: mux thresholds final fallback and changing constants") {
    GpuFixture gpu;
    if (!gpu.available) return;
    for (uint32_t flags : {0u, uint32_t(kCombinerMuxMsb)}) {
        auto draw = diffuse_draw();
        draw.combiner.stage_count = 2; draw.combiner.flags = flags;
        draw.combiner.rgb_inputs[1] = 0x04200520;
        draw.combiner.rgb_outputs[1] = 0x00004C00;
        draw.combiner.alpha_inputs[1] = 0x14201520;
        draw.combiner.alpha_outputs[1] = 0x00004C00;
        gpu.compile(draw);
        for (float alpha : {0.0f, 1.0f / 255, 2.0f / 255, 0.499f, 0.5f, 0.501f, 1.0f}) {
            CAPTURE(flags); CAPTURE(alpha);
            PixelInputs inputs; inputs.diffuse[3] = alpha;
            gpu.check_current(draw, inputs);
        }
    }
    for (uint32_t final_flags : {0u, 32u, 64u, 128u, 224u}) {
        auto draw = diffuse_draw();
        draw.combiner.final_abcd = 0x0F0E0401;
        draw.combiner.final_efg = 0x04051C00 | final_flags;
        gpu.check(draw);
    }
    auto draw = diffuse_draw();
    draw.combiner.flags = kCombinerSpecular | kCombinerUniqueC0 | kCombinerUniqueC1;
    draw.combiner.stage_count = 2;
    draw.combiner.rgb_inputs[1] = 0x01200220; draw.combiner.rgb_outputs[1] = 0x00000C00;
    gpu.compile(draw);
    for (float constant : {0.0f, 0.25f, 0.75f, 1.0f}) {
        for (float& channel : draw.combiner.c0[1]) channel = constant;
        for (float& channel : draw.combiner.c1[1]) channel = 0.2f;
        gpu.check_current(draw, {});
    }
}

TEST_CASE("combiner source GPU: texture modes and every alpha boundary") {
    GpuFixture gpu;
    if (!gpu.available) return;
    for (uint32_t mode : {0u, 1u, 2u, 4u, 6u}) {
        for (uint32_t stage = 0; stage < 4; ++stage) {
            auto draw = diffuse_draw();
            draw.combiner.texture_modes[stage] = mode;
            draw.program.combiner_textures = uint8_t(1u << stage);
            draw.combiner.rgb_inputs[0] = ((8u + stage) << 24) | 0x00200000;
            draw.combiner.alpha_inputs[0] = ((24u + stage) << 24) | 0x00200000;
            gpu.check(draw);
        }
    }
    for (uint32_t func = 0; func < 8; ++func) {
        auto draw = diffuse_draw(); draw.program.alpha_test = CompareFunc(func);
        draw.pixel_uniforms.alpha_ref = 128.0f / 255;
        gpu.compile(draw);
        for (int alpha : {127, 128, 129}) {
            PixelInputs inputs; inputs.diffuse[3] = float(alpha) / 255;
            const bool passes[] = {false, alpha < 128, alpha == 128, alpha <= 128,
                                   alpha > 128, alpha != 128, alpha >= 128, true};
            CAPTURE(func); CAPTURE(alpha);
            if (passes[func]) gpu.check_current(draw, inputs);
            else CHECK((gpu.render(draw, inputs) == std::array<uint8_t, 4>{}));
        }
    }
}
