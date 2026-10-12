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
