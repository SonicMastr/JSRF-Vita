// rhi's M3b value types: texture level sizes, pixel-stage rules and the cache-key comparisons (spec M3b §4.2).
#include <doctest/doctest.h>
#include <rhi/rhi.h>

TEST_CASE("texture_level_size gives each level's tightly packed bytes") {
    const rhi::TextureDesc rgba{rhi::TextureFormat::RGBA8, 4, 2, 3};
    CHECK(rhi::texture_level_size(rgba, 0) == 32);   // 4 x 2 x 4 bytes
    CHECK(rhi::texture_level_size(rgba, 1) == 8);    // 2 x 1 x 4
    CHECK(rhi::texture_level_size(rgba, 2) == 4);    // 1 x 1 (each side stops at 1)
    const rhi::TextureDesc dxt1{rhi::TextureFormat::BC1, 512, 512, 10};
    CHECK(rhi::texture_level_size(dxt1, 0) == 131072);   // 128 x 128 blocks x 8 bytes
    CHECK(rhi::texture_level_size(dxt1, 8) == 8);        // 2 x 2 texels: one partial block
    CHECK(rhi::texture_level_size(dxt1, 9) == 8);        // 1 x 1
    const rhi::TextureDesc dxt3{rhi::TextureFormat::BC2, 16, 8, 1};
    CHECK(rhi::texture_level_size(dxt3, 0) == 128);   // 4 x 2 blocks x 16 bytes
    CHECK(rhi::texture_level_size(dxt3, 32) == 0);    // no such level
}

TEST_CASE("pixel stages run until a Disable colour op, and read their texture through an argument or the op") {
    rhi::ProgramKey key;   // both stages Disable
    CHECK_FALSE(rhi::program_stage_active(key, 0));
    key.stages[0].color_op = rhi::StageOp::SelectArg2;   // arg2 = CURRENT: no texture
    key.stages[1].color_op = rhi::StageOp::Modulate;     // TEXTURE x CURRENT
    CHECK(rhi::program_stage_active(key, 0));
    CHECK(rhi::program_stage_active(key, 1));
    CHECK_FALSE(rhi::program_reads_texture(key, 0));
    CHECK(rhi::program_reads_texture(key, 1));
    key.stages[0].alpha_op = rhi::StageOp::SelectArg1;   // alpha arg1 = TEXTURE
    CHECK(rhi::program_reads_texture(key, 0));
    key.stages[0].color_op = rhi::StageOp::Disable;      // ends the chain before stage 1
    CHECK_FALSE(rhi::program_stage_active(key, 1));
    CHECK_FALSE(rhi::program_reads_texture(key, 1));
    rhi::ProgramKey blend;
    blend.stages[0].color_op = rhi::StageOp::BlendTextureAlpha;
    blend.stages[0].color_arg1 = blend.stages[0].color_arg2 = rhi::StageArg::Diffuse;
    CHECK(rhi::program_reads_texture(blend, 0));   // the op reads the texture's alpha
}

TEST_CASE("cache keys compare every field that matters") {
    rhi::PipelineState a, b;
    CHECK(a == b);
    b.stencil.pass = rhi::StencilOp::IncrementClamp;
    CHECK_FALSE(a == b);

    rhi::Sampler s1, s2;
    s2.lod_bias = -0.8f;
    CHECK_FALSE(s1 == s2);

    rhi::ProgramKey k1, k2;
    CHECK(k1 == k2);
    k2.tex_matrix[1] = true;
    CHECK_FALSE(k1 == k2);

    // Layouts compare only their used attributes.
    rhi::VertexLayout l1, l2;
    l1.stride = l2.stride = 16;
    l1.count = l2.count = 1;
    l1.attributes[0] = l2.attributes[0] = {rhi::AttribSlot::Position, rhi::AttribType::Float3, 0};
    l2.attributes[3] = {rhi::AttribSlot::Tex1, rhi::AttribType::Float2, 8};   // unused
    CHECK(l1 == l2);
    l2.attributes[0].type = rhi::AttribType::Float4;
    CHECK_FALSE(l1 == l2);
}
