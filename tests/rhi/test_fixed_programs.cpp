// The fixed GPU programs (spec M3b §4.4, M3b-D3): the embedded DXBC blobs, and how a ProgramKey becomes the integer
// uniform blocks the programs branch on. Neither needs a GPU.
#include <doctest/doctest.h>
#include <rhi/rhi.h>

#include <cstring>

#include "sdlgpu/fixed_programs.h"
#include "sdlgpu/program_uniforms.h"

namespace {

// A DXBC container starts with "DXBC", a 16-byte checksum and the version 1, then its total size at byte 24.
void check_dxbc(const rhi::detail::ShaderBlob& blob) {
    REQUIRE(blob.size > 28);
    CHECK(std::memcmp(blob.data, "DXBC", 4) == 0);
    uint32_t total_size = 0;
    std::memcpy(&total_size, blob.data + 24, 4);
    CHECK(total_size == blob.size);
}

}  // namespace

TEST_CASE("the fixed programs are embedded as whole DXBC containers") {
    check_dxbc(rhi::detail::fixed_vertex_program());
    check_dxbc(rhi::detail::fixed_pixel_program());
}

TEST_CASE("vertex_key_uniforms carries the vertex half of the key and spots D3DCOLOR attributes") {
    rhi::ProgramKey key;
    key.vertex = rhi::VertexMode::FixedFunction;
    key.lighting = true;
    key.tex_source[0] = rhi::TexSource::CameraSpaceNormal;
    key.tex_source[1] = rhi::TexSource::UV1;
    key.tex_matrix[0] = true;
    rhi::VertexLayout layout;   // FVF 0x042 XYZ | DIFFUSE: a float3 position and a D3DCOLOR
    layout.stride = 16;
    layout.count = 2;
    layout.attributes[0] = {rhi::AttribSlot::Position, rhi::AttribType::Float3, 0};
    layout.attributes[1] = {rhi::AttribSlot::Diffuse, rhi::AttribType::UByte4Norm, 12};
    const rhi::detail::VertexKeyUniforms u = rhi::detail::vertex_key_uniforms(key, layout);
    CHECK(u.vertex_mode == 0);
    CHECK(u.lighting == 1);
    CHECK(u.tex_source[0] == 2);
    CHECK(u.tex_source[1] == 1);
    CHECK(u.tex_matrix[0] == 1);
    CHECK(u.tex_matrix[1] == 0);
    CHECK(u.diffuse_bgra == 1);
    CHECK(u.specular_bgra == 0);   // no specular attribute
}

TEST_CASE("vertex_key_uniforms never lights pre-transformed vertices") {
    rhi::ProgramKey key;
    key.vertex = rhi::VertexMode::PreTransformed;
    key.lighting = true;   // LIGHTING = 1 is the default and stays on for some XYZRHW draws (facts §8)
    rhi::VertexLayout layout;
    layout.stride = 32;
    layout.count = 2;
    layout.attributes[0] = {rhi::AttribSlot::Position, rhi::AttribType::Float4, 0};
    layout.attributes[1] = {rhi::AttribSlot::Diffuse, rhi::AttribType::Float4, 16};
    const rhi::detail::VertexKeyUniforms u = rhi::detail::vertex_key_uniforms(key, layout);
    CHECK(u.vertex_mode == 1);
    CHECK(u.lighting == 0);
    CHECK(u.diffuse_bgra == 0);   // a float colour is already R, G, B, A
}

TEST_CASE("pixel_key_uniforms carries the active stages and the alpha function") {
    rhi::ProgramKey key;
    // The title's stage chain (facts §8): stage 0 MODULATE(TEXTURE, DIFFUSE) with alpha SELECTARG2 (DIFFUSE), stage 1
    // BLENDTEXTUREALPHA(TEXTURE, CURRENT) with alpha MODULATE; the logos' alpha test is GREATER.
    key.stages[0] = {rhi::StageOp::Modulate, rhi::StageArg::Texture, rhi::StageArg::Diffuse,
                     rhi::StageOp::SelectArg2, rhi::StageArg::Texture, rhi::StageArg::Diffuse};
    key.stages[1] = {rhi::StageOp::BlendTextureAlpha, rhi::StageArg::Texture, rhi::StageArg::Current,
                     rhi::StageOp::Modulate, rhi::StageArg::Texture, rhi::StageArg::Current};
    key.alpha_test = rhi::CompareFunc::Greater;
    const rhi::detail::PixelKeyUniforms u = rhi::detail::pixel_key_uniforms(key);
    // Values: StageOp Modulate 1, SelectArg2 3, BlendTextureAlpha 4; StageArg Texture 0, Current 1, Diffuse 2.
    CHECK(u.stage_color[0][0] == 1);
    CHECK(u.stage_color[0][1] == 0);
    CHECK(u.stage_color[0][2] == 2);
    CHECK(u.stage_alpha[0][0] == 3);
    CHECK(u.stage_alpha[0][2] == 2);
    CHECK(u.stage_color[1][0] == 4);
    CHECK(u.stage_color[1][2] == 1);
    CHECK(u.stage_alpha[1][0] == 1);
    CHECK(u.alpha_test[0] == 4);   // CompareFunc::Greater

    key.stages[0].color_op = rhi::StageOp::Disable;   // ends the chain: stage 1 is not passed on
    const rhi::detail::PixelKeyUniforms off = rhi::detail::pixel_key_uniforms(key);
    CHECK(off.stage_color[0][0] == 0);
    CHECK(off.stage_color[1][0] == 0);
    CHECK(off.stage_alpha[1][0] == 0);
}
