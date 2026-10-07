#include "program_uniforms.h"

namespace rhi::detail {

// The programs compare these blocks against #defines in sdlgpu/shaders/fixed_common.hlsli and
// gles2/shaders/common.glsl; these pin the values.
static_assert(int(VertexMode::FixedFunction) == 0 && int(VertexMode::PreTransformed) == 1, "VERTEX_MODE_*");
static_assert(int(TexSource::UV0) == 0 && int(TexSource::UV1) == 1 && int(TexSource::CameraSpaceNormal) == 2,
              "TEX_SOURCE_*");
static_assert(int(StageOp::Disable) == 0 && int(StageOp::Modulate) == 1 && int(StageOp::SelectArg1) == 2 &&
                  int(StageOp::SelectArg2) == 3 && int(StageOp::BlendTextureAlpha) == 4,
              "OP_*");
static_assert(int(StageArg::Texture) == 0 && int(StageArg::Current) == 1 && int(StageArg::Diffuse) == 2, "ARG_*");
static_assert(int(CompareFunc::Never) == 0 && int(CompareFunc::Less) == 1 && int(CompareFunc::Equal) == 2 &&
                  int(CompareFunc::LessEqual) == 3 && int(CompareFunc::Greater) == 4 &&
                  int(CompareFunc::NotEqual) == 5 && int(CompareFunc::GreaterEqual) == 6 &&
                  int(CompareFunc::Always) == 7,
              "CMP_*");

namespace {

// A D3DCOLOR attribute arrives as UByte4Norm (rhi's rule, draw_types.h); a float colour does not need reordering.
bool is_d3dcolor(const VertexLayout& layout, AttribSlot slot) {
    for (uint8_t i = 0; i < layout.count && i < 8; ++i) {
        if (layout.attributes[i].slot == slot) return layout.attributes[i].type == AttribType::UByte4Norm;
    }
    return false;
}

}  // namespace

VertexKeyUniforms vertex_key_uniforms(const ProgramKey& key, const VertexLayout& layout) {
    VertexKeyUniforms u;
    u.vertex_mode = int32_t(key.vertex);
    // Only fixed-function vertices are lit. Pre-transformed ones are XYZRHW vertices, which the XDK's pass-through
    // program never lights, or interpreter output, whose colours the vertex program already computed (facts §1, §8).
    u.lighting = key.vertex == VertexMode::FixedFunction && key.lighting ? 1 : 0;
    for (int stage = 0; stage < 2; ++stage) {
        u.tex_source[stage] = int32_t(key.tex_source[stage]);
        u.tex_matrix[stage] = key.tex_matrix[stage] ? 1 : 0;
    }
    u.diffuse_bgra = is_d3dcolor(layout, AttribSlot::Diffuse) ? 1 : 0;
    u.specular_bgra = is_d3dcolor(layout, AttribSlot::Specular) ? 1 : 0;
    return u;
}

PixelKeyUniforms pixel_key_uniforms(const ProgramKey& key) {
    PixelKeyUniforms u;
    for (int stage = 0; stage < 2; ++stage) {
        if (!program_stage_active(key, stage)) break;   // a Disable stage ends the chain; the rest stay 0 (Disable)
        const StageKey& s = key.stages[stage];
        u.stage_color[stage][0] = int32_t(s.color_op);
        u.stage_color[stage][1] = int32_t(s.color_arg1);
        u.stage_color[stage][2] = int32_t(s.color_arg2);
        u.stage_alpha[stage][0] = int32_t(s.alpha_op);
        u.stage_alpha[stage][1] = int32_t(s.alpha_arg1);
        u.stage_alpha[stage][2] = int32_t(s.alpha_arg2);
    }
    u.alpha_test[0] = int32_t(key.alpha_test);
    u.alpha_test[1] = key.combiners ? 1 : 0;
    return u;
}

}  // namespace rhi::detail
