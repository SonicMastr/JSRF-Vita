// How a draw's program key and combiner words become the GLES2 programs' uniforms (spec M13 §3, M15;
// libs/rhi/src/gles2/program_inputs.h). GLSL ES 1.00 has no unsigned integers or bit operations, so the words are taken
// apart on the CPU. None of this needs a GPU.
#include <doctest/doctest.h>
#include <rhi/rhi.h>

#include "gles2/program_inputs.h"
#include "program_uniforms.h"

namespace {

void check_vec4(const float actual[4], float x, float y, float z, float w) {
    CHECK(actual[0] == x);
    CHECK(actual[1] == y);
    CHECK(actual[2] == z);
    CHECK(actual[3] == w);
}

}  // namespace

TEST_CASE("combiner_inputs splits each input word into its four bytes, A first") {
    rhi::CombinerUniforms u;
    u.rgb_inputs[0] = 0xC4C80000;   // A = V0 signed identity (0xC4), B = T0 signed identity (0xC8), C = D = ZERO
    u.alpha_inputs[4] = 0xD1DA1020;
    const rhi::gles2::CombinerInputs in = rhi::gles2::combiner_inputs(u);
    check_vec4(in.rgb_inputs[0], 0xC4, 0xC8, 0, 0);
    check_vec4(in.alpha_inputs[4], 0xD1, 0xDA, 0x10, 0x20);
    check_vec4(in.rgb_inputs[1], 0, 0, 0, 0);
}

TEST_CASE("combiner_inputs gives an output word's CD, AB and sum destinations and its flags byte") {
    rhi::CombinerUniforms u;
    // AB dot product with blue-to-alpha (flags 0x82) into R1 (13); the sum into R0 (12); CD into T3 (11).
    u.rgb_outputs[2] = (0x82u << 12) | (0xCu << 8) | (0xDu << 4) | 0xBu;
    u.alpha_outputs[7] = (0x3Cu << 12) | (0x4u << 4);   // a mux with mapping 7 (bits 3-5) into V0 from AB
    const rhi::gles2::CombinerInputs in = rhi::gles2::combiner_inputs(u);
    check_vec4(in.rgb_outputs[2], 0xB, 0xD, 0xC, 0x82);
    check_vec4(in.alpha_outputs[7], 0, 4, 0, 0x3C);
}

TEST_CASE("combiner_inputs splits the final combiner's words and says whether it is defined") {
    rhi::CombinerUniforms u;
    u.final_abcd = 0x0D000C00;   // A = R1, B = 0, C = R0, D = 0
    u.final_efg = 0x08043420u;   // E = T0, F = V0, G = 1 - V0.a, COMPLEMENT_R0
    rhi::gles2::CombinerInputs in = rhi::gles2::combiner_inputs(u);
    check_vec4(in.final_abcd, 0x0D, 0x00, 0x0C, 0x00);
    check_vec4(in.final_efg, 0x08, 0x04, 0x34, 0x20);
    CHECK(in.extras[3] == 1.0f);

    u.final_abcd = 0;
    u.final_efg = 0x00000020u;   // only the flags byte set: still a defined final combiner (spec M5-D4 reads the words)
    CHECK(rhi::gles2::combiner_inputs(u).extras[3] == 1.0f);
    u.final_efg = 0;
    CHECK(rhi::gles2::combiner_inputs(u).extras[3] == 0.0f);   // both zero: the fixed-function final combiner
}

TEST_CASE("combiner_inputs carries the stage count, the flags, PSInputTexture's stages and the texture modes") {
    rhi::CombinerUniforms u;
    u.stage_count = 5;
    // MSB mux, unique C0 and C1, SPECULARENABLE; stage 2 reads stage 1 (bits 16-19), stage 3 reads stage 2 (20-23).
    u.flags = rhi::kCombinerMuxMsb | rhi::kCombinerUniqueC0 | rhi::kCombinerUniqueC1 | rhi::kCombinerSpecular |
              0x00210000u;
    u.texture_modes[0] = 1;
    u.texture_modes[1] = 6;
    u.texture_modes[3] = 4;
    const rhi::gles2::CombinerInputs in = rhi::gles2::combiner_inputs(u);
    check_vec4(in.settings, 5, 1, 1, 1);
    check_vec4(in.extras, 1, 1, 2, 0);
    check_vec4(in.texture_modes, 1, 6, 0, 4);

    rhi::CombinerUniforms plain;
    plain.flags = rhi::kCombinerUniqueC1;
    const rhi::gles2::CombinerInputs off = rhi::gles2::combiner_inputs(plain);
    check_vec4(off.settings, 0, 0, 0, 1);
    check_vec4(off.extras, 0, 0, 0, 0);
}

TEST_CASE("the key inputs carry the vertex and stage keys and the alpha test as floats") {
    rhi::ProgramKey key;
    key.vertex = rhi::VertexMode::FixedFunction;
    key.lighting = true;
    key.tex_source[1] = rhi::TexSource::CameraSpaceNormal;
    key.tex_matrix[1] = true;
    key.stages[0] = {rhi::StageOp::Modulate, rhi::StageArg::Texture, rhi::StageArg::Diffuse,
                     rhi::StageOp::SelectArg2, rhi::StageArg::Texture, rhi::StageArg::Diffuse};
    key.alpha_test = rhi::CompareFunc::Greater;
    rhi::VertexLayout layout;
    layout.stride = 16;
    layout.count = 2;
    layout.attributes[0] = {rhi::AttribSlot::Position, rhi::AttribType::Float3, 0};
    layout.attributes[1] = {rhi::AttribSlot::Diffuse, rhi::AttribType::UByte4Norm, 12};

    const rhi::gles2::VertexKeyInputs v =
        rhi::gles2::vertex_key_inputs(rhi::detail::vertex_key_uniforms(key, layout));
    check_vec4(v.key0, 0, 1, 0, 2);   // FixedFunction, lit, stage 0 UV0, stage 1 camera-space normal
    check_vec4(v.key1, 0, 1, 1, 0);   // stage 1's matrix, a D3DCOLOR diffuse

    rhi::PixelUniforms pixel;
    pixel.alpha_ref = 0x80 / 255.0f;
    const rhi::gles2::StageInputs s = rhi::gles2::stage_inputs(rhi::detail::pixel_key_uniforms(key), pixel);
    check_vec4(s.color[0], 1, 0, 2, 0);   // MODULATE(TEXTURE, DIFFUSE)
    check_vec4(s.alpha[0], 3, 0, 2, 0);   // SELECTARG2
    check_vec4(s.color[1], 0, 0, 0, 0);   // Disable
    check_vec4(s.alpha_test, 4, 0x80 / 255.0f, 0, 0);
}

TEST_CASE("lod_bias_inputs gives each stage's sampler bias") {
    rhi::DrawCall d;
    d.textures[0].sampler.lod_bias = -0.5f;
    d.textures[3].sampler.lod_bias = 1.25f;
    float bias[4];
    rhi::gles2::lod_bias_inputs(d, bias);
    check_vec4(bias, -0.5f, 0, 0, 1.25f);
}
