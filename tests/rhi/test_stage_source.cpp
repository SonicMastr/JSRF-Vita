#include <doctest/doctest.h>
#include "gles2/stage_source.h"

TEST_CASE("Stage source: complete fragment identity ignores only vertex and numeric state") {
    rhi::DrawCall draw;
    const auto key = rhi::gles2::make_stage_key(draw.program);
    draw.program.vertex = rhi::VertexMode::Nv2a;
    draw.program.lighting = true; draw.program.tex_matrix[0] = true;
    draw.pixel_uniforms.alpha_ref = 0.5f; draw.textures[0].sampler.lod_bias = 2;
    CHECK(rhi::gles2::make_stage_key(draw.program) == key);
    for (size_t field = 0; field < key.values.size(); ++field) {
        auto changed = key; changed.values[field] ^= 1;
        CHECK_FALSE(changed == key);
    }
}
TEST_CASE("Stage source: malformed structural values reject without partial source") {
    auto key = rhi::gles2::make_stage_key(rhi::ProgramKey{});
    for (size_t field = 0; field < key.values.size(); ++field) {
        auto bad = key; bad.values[field] = 255;
        std::string source = "stale", reason;
        CHECK_FALSE(rhi::gles2::build_stage_source(bad, source, reason));
        CHECK(source.empty()); CHECK_FALSE(reason.empty());
    }
}

// ---- Non-dependent reads (spec M16-D2b, gles2/direct_reads.h) ----

namespace {
// Stage 0 MODULATE(TEXTURE, DIFFUSE) and stage 1 MODULATE(TEXTURE, CURRENT): the logos' two textured stages.
rhi::ProgramKey two_textured_stages() {
    rhi::ProgramKey program;
    program.stages[0] = {rhi::StageOp::Modulate, rhi::StageArg::Texture, rhi::StageArg::Diffuse,
                         rhi::StageOp::Modulate, rhi::StageArg::Texture, rhi::StageArg::Diffuse};
    program.stages[1] = {rhi::StageOp::Modulate, rhi::StageArg::Texture, rhi::StageArg::Current,
                         rhi::StageOp::Modulate, rhi::StageArg::Texture, rhi::StageArg::Current};
    return program;
}
std::string stage_source(const rhi::gles2::StageProgramKey& key) {
    std::string source, reason;
    REQUIRE_MESSAGE(rhi::gles2::build_stage_source(key, source, reason), reason);
    return source;
}
}  // namespace

TEST_CASE("Stage source: without direct-read bits both stages keep their LOD bias") {
    const auto source = stage_source(rhi::gles2::make_stage_key(two_textured_stages()));
    CHECK(source.find("uniform vec4 lod_bias;") != std::string::npos);
    CHECK(source.find("texture2D(stage_texture0, frag_uv0.xy, lod_bias.x);") != std::string::npos);
    CHECK(source.find("texture2D(stage_texture1, frag_uv1.xy, lod_bias.y);") != std::string::npos);
}

TEST_CASE("Stage source: an LOD-free stage samples its varying without the bias") {
    auto key = rhi::gles2::make_stage_key(two_textured_stages());
    rhi::gles2::set_direct_reads(key, 1);
    auto source = stage_source(key);
    CHECK(source.find("vec4 texel0 = texture2D(stage_texture0, frag_uv0.xy);") != std::string::npos);
    CHECK(source.find("texture2D(stage_texture1, frag_uv1.xy, lod_bias.y);") != std::string::npos);
    rhi::gles2::set_direct_reads(key, 3);
    source = stage_source(key);
    CHECK(source.find("vec4 texel1 = texture2D(stage_texture1, frag_uv1.xy);") != std::string::npos);
    // No stage reads the bias any more, so the uniform is not declared.
    CHECK(source.find("lod_bias") == std::string::npos);
}

TEST_CASE("Stage source: the LOD-free bits are structural and kept only for sampled stages") {
    const auto plain = rhi::gles2::make_stage_key(two_textured_stages());
    auto direct = plain;
    rhi::gles2::set_direct_reads(direct, 1);
    CHECK_FALSE(direct == plain);
    // Stage 1 after a Disable, or one that reads no texture, has no sample to change.
    auto program = two_textured_stages();
    program.stages[1].color_op = rhi::StageOp::Disable;
    auto disabled = rhi::gles2::make_stage_key(program);
    const auto disabled_plain = disabled;
    rhi::gles2::set_direct_reads(disabled, 2);
    CHECK(disabled == disabled_plain);
    program = two_textured_stages();
    program.stages[0] = {rhi::StageOp::SelectArg1, rhi::StageArg::Diffuse, rhi::StageArg::Current,
                         rhi::StageOp::SelectArg1, rhi::StageArg::Diffuse, rhi::StageArg::Current};
    auto untextured = rhi::gles2::make_stage_key(program);
    rhi::gles2::set_direct_reads(untextured, 3);
    CHECK(untextured.lod_free == 2);
}
