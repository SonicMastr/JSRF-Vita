#include <doctest/doctest.h>
#include "gles2/draw_uniforms.h"
#include "gles2/programs.h"
#include <cstring>
#include <limits>
#include <vector>

namespace {
struct Upload { rhi::gl::GLint location; std::vector<float> values; };
std::vector<Upload> uploads;
void RHI_GL_APIENTRY vec4(rhi::gl::GLint location, rhi::gl::GLsizei count, const float* values) {
    uploads.push_back({location, {values, values + count * 4}});
}
void RHI_GL_APIENTRY matrix4(rhi::gl::GLint location, rhi::gl::GLsizei count,
                           rhi::gl::GLboolean transpose, const float* values) {
    CHECK(transpose == 0);
    uploads.push_back({location, {values, values + count * 16}});
}
rhi::gl::Functions functions() {
    rhi::gl::Functions gl{};
    gl.Uniform4fv = vec4;
    gl.UniformMatrix4fv = matrix4;
    uploads.clear();
    return gl;
}
}

TEST_CASE("draw uniforms retain independent program state across draws and frame boundaries") {
    const auto gl = functions();
    rhi::gles2::FixedProgram a, b;
    a.world_view_proj = b.world_view_proj = 4;
    a.vertex_key0 = b.vertex_key0 = -20; // Vita locations can be negative; only -1 is absent.
    rhi::DrawCall draw;
    rhi::gles2::upload_draw_uniforms(gl, a, draw);
    REQUIRE(uploads.size() == 2);
    CHECK(uploads[0].values.size() == 16);
    rhi::gles2::upload_draw_uniforms(gl, a, draw);
    CHECK(uploads.size() == 2);
    rhi::gles2::upload_draw_uniforms(gl, b, draw);
    CHECK(uploads.size() == 4);
    rhi::gles2::upload_draw_uniforms(gl, a, draw);
    CHECK(uploads.size() == 4);
    draw.vertex_uniforms.world_view_proj[3] = 7;
    rhi::gles2::upload_draw_uniforms(gl, a, draw);
    REQUIRE(uploads.size() == 5);
    CHECK(uploads.back().values[3] == 7);
}

TEST_CASE("draw uniforms refresh changed constants and preserve signed zero and NaN bits") {
    const auto gl = functions();
    rhi::gles2::FixedProgram program;
    program.specialized = true;
    program.direct_c0[0] = -33;
    rhi::DrawCall draw;
    draw.program.combiners = true;
    rhi::gles2::upload_draw_uniforms(gl, program, draw);
    REQUIRE(uploads.size() == 1);
    draw.combiner.c0[0][0] = -0.0f;
    rhi::gles2::upload_draw_uniforms(gl, program, draw);
    REQUIRE(uploads.size() == 2);
    uint32_t bits = 0;
    std::memcpy(&bits, &uploads.back().values[0], sizeof bits);
    CHECK(bits == 0x80000000u);
    draw.combiner.c0[0][0] = std::numeric_limits<float>::quiet_NaN();
    rhi::gles2::upload_draw_uniforms(gl, program, draw);
    REQUIRE(uploads.size() == 3);
    rhi::gles2::upload_draw_uniforms(gl, program, draw);
    CHECK(uploads.size() == 3);
    bits = 0x7fc00042u;
    std::memcpy(&draw.combiner.c0[0][0], &bits, sizeof bits);
    rhi::gles2::upload_draw_uniforms(gl, program, draw);
    REQUIRE(uploads.size() == 4);
    std::memcpy(&bits, &uploads.back().values[0], sizeof bits);
    CHECK(bits == 0x7fc00042u);
}

TEST_CASE("draw uniforms refresh generic arrays and restore combiner state after stage draws") {
    const auto gl = functions();
    rhi::gles2::FixedProgram program;
    program.stage_c0 = 3;
    program.alpha_test = 4;
    program.lod_bias = 5;
    rhi::DrawCall draw;
    draw.program.combiners = true;
    rhi::gles2::upload_draw_uniforms(gl, program, draw);
    REQUIRE(uploads.size() == 3);
    CHECK(uploads.back().values.size() == 32);
    draw.combiner.c0[7][3] = 0.75f;
    rhi::gles2::upload_draw_uniforms(gl, program, draw);
    REQUIRE(uploads.size() == 4);
    CHECK(uploads.back().values[31] == 0.75f);
    draw.program.combiners = false;
    rhi::gles2::upload_draw_uniforms(gl, program, draw);
    CHECK(uploads.size() == 4); // only actual bound values matter, not unused fields
    draw.pixel_uniforms.alpha_ref = 0.5f;
    rhi::gles2::upload_draw_uniforms(gl, program, draw);
    CHECK(uploads.size() == 5);
}
