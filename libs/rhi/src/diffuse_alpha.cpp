#include "rhi/diffuse_alpha.h"

#include <cmath>

#include "rhi/vertex_payload.h"

namespace rhi {

bool colour_kept(const PipelineState& p) {
    return p.color_write_mask == 0 ||
           (p.blend_enable && p.src == BlendFactor::Zero && p.dst == BlendFactor::One && p.blend_op == BlendOp::Add);
}

bool stage_alpha_one_when_diffuse_one(const ProgramKey& key) {
    if (key.combiners) return false;
    // Whether an argument's alpha is 1.0: DIFFUSE is, CURRENT is what the stages before left, TEXTURE is not known.
    bool current_one = true;   // current = frag_diffuse
    const auto one = [&current_one](StageArg argument) {
        return argument == StageArg::Diffuse || (argument == StageArg::Current && current_one);
    };
    for (int stage = 0; stage < 2 && program_stage_active(key, stage); ++stage) {
        const StageKey& s = key.stages[stage];
        switch (s.alpha_op) {
        case StageOp::Disable: break;   // CURRENT's alpha stays (stage_source.cpp: alpha_disabled)
        case StageOp::SelectArg1: current_one = one(s.alpha_arg1); break;
        case StageOp::SelectArg2: current_one = one(s.alpha_arg2); break;
        case StageOp::Modulate: current_one = one(s.alpha_arg1) && one(s.alpha_arg2); break;   // 1 x 1 is 1
        case StageOp::BlendTextureAlpha: current_one = false; break;   // weighted by the texture's alpha
        }
    }
    return current_one;
}

bool alpha_test_passes_one(CompareFunc func, float alpha_ref) {
    if (!(alpha_ref >= 0.0f && alpha_ref <= 1.0f)) return false;   // NaN included
    // The reference byte as both programs round it (alpha_test.glsl round_up_half).
    const float reference = std::floor(alpha_ref * 255.0f + 0.5f);
    if (func == CompareFunc::Greater) return reference <= 254.0f;
    return func == CompareFunc::GreaterEqual;
}

bool wants_diffuse_alpha_proof(const DrawCall& draw) {
    return colour_kept(draw.pipeline) && stage_alpha_one_when_diffuse_one(draw.program) &&
           alpha_test_passes_one(draw.program.alpha_test, draw.pixel_uniforms.alpha_ref);
}

bool prove_diffuse_alpha(DrawCall& draw, const uint8_t* vertices) {
    draw.diffuse_alpha_one = false;
    if (!vertices || draw.program.vertex != VertexMode::FixedFunction || draw.program.lighting ||
        !wants_diffuse_alpha_proof(draw))
        return false;
    const VertexLayout& layout = draw.layout;
    const size_t stride = layout.stride;
    const VertexAttribute* diffuse = nullptr;
    for (uint8_t a = 0; a < layout.count && a < 8; ++a)
        if (layout.attributes[a].slot == AttribSlot::Diffuse) diffuse = &layout.attributes[a];
    if (!diffuse || diffuse->type != AttribType::UByte4Norm || stride == 0 || size_t(diffuse->offset) + 4 > stride ||
        draw.vertices.size < stride)
        return false;
    const size_t alpha = size_t(diffuse->offset) + 3;
    for (size_t vertex = 0; vertex + stride <= draw.vertices.size; vertex += stride)
        if (vertices[vertex + alpha] != 255) return false;
    draw.diffuse_alpha_one = true;
    return true;
}

bool diffuse_alpha_is_one(const DrawCall& draw) {
    switch (draw.program.vertex) {
    case VertexMode::Nv2a:
        return draw.vertex_data && !draw.vertex_data->shader().writes_diffuse_alpha();
    case VertexMode::FixedFunction:
        if (draw.program.lighting) return draw.vertex_uniforms.material_diffuse[3] >= 1.0f;   // NaN is not
        return draw.diffuse_alpha_one;
    case VertexMode::PreTransformed:
        return false;
    }
    return false;
}

bool alpha_test_certified(const DrawCall& draw) {
    return stage_alpha_one_when_diffuse_one(draw.program) &&
           alpha_test_passes_one(draw.program.alpha_test, draw.pixel_uniforms.alpha_ref) && diffuse_alpha_is_one(draw);
}

}  // namespace rhi
