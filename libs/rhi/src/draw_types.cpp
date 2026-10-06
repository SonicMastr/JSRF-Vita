// Helpers and comparisons for rhi's M3b value types (spec M3b §4.2).
#include <algorithm>

#include "rhi/rhi.h"

namespace rhi {
namespace {

// 4x4 blocks along one side, a partial block counting as a whole one.
uint32_t blocks(uint32_t texels) {
    return (texels + 3) / 4;
}

// Whether `op` reads its stage's texture, given its two arguments.
bool op_reads_texture(StageOp op, StageArg arg1, StageArg arg2) {
    switch (op) {
        case StageOp::Disable: return false;
        case StageOp::Modulate: return arg1 == StageArg::Texture || arg2 == StageArg::Texture;
        case StageOp::SelectArg1: return arg1 == StageArg::Texture;
        case StageOp::SelectArg2: return arg2 == StageArg::Texture;
        case StageOp::BlendTextureAlpha: return true;   // blends by the stage's texture alpha (D3DTOP_BLENDTEXTUREALPHA)
    }
    return false;
}

}  // namespace

uint32_t texture_level_size(const TextureDesc& desc, uint32_t mip) {
    if (mip >= 32) return 0;   // no level: the width or height would shift past its 32 bits
    const uint32_t width = std::max<uint32_t>(1, desc.width >> mip);
    const uint32_t height = std::max<uint32_t>(1, desc.height >> mip);
    switch (desc.format) {
        case TextureFormat::RGBA8: return width * height * 4;
        case TextureFormat::BC1: return blocks(width) * blocks(height) * 8;
        case TextureFormat::BC2: return blocks(width) * blocks(height) * 16;
        case TextureFormat::D24S8: return width * height * 4;   // never uploaded; the size is for completeness
    }
    return 0;
}

bool program_stage_active(const ProgramKey& key, int stage) {
    if (stage < 0 || stage > 1) return false;   // the fixed-function stage path has two stages (spec M5-D5)
    for (int s = 0; s <= stage; ++s) {
        if (key.stages[s].color_op == StageOp::Disable) return false;
    }
    return true;
}

bool program_reads_texture(const ProgramKey& key, int stage) {
    if (key.combiners) return stage >= 0 && stage < 4 && (key.combiner_textures >> stage & 1) != 0;
    if (!program_stage_active(key, stage)) return false;
    const StageKey& s = key.stages[stage];
    return op_reads_texture(s.color_op, s.color_arg1, s.color_arg2) ||
           op_reads_texture(s.alpha_op, s.alpha_arg1, s.alpha_arg2);
}

bool operator==(const StencilState& a, const StencilState& b) {
    return a.enable == b.enable && a.func == b.func && a.ref == b.ref && a.read_mask == b.read_mask &&
           a.write_mask == b.write_mask && a.fail == b.fail && a.depth_fail == b.depth_fail && a.pass == b.pass;
}

bool operator==(const PipelineState& a, const PipelineState& b) {
    return a.blend_enable == b.blend_enable && a.src == b.src && a.dst == b.dst && a.blend_op == b.blend_op &&
           a.color_write_mask == b.color_write_mask && a.depth_enable == b.depth_enable &&
           a.depth_func == b.depth_func && a.depth_write == b.depth_write && a.stencil == b.stencil &&
           a.cull == b.cull && a.front_face == b.front_face;
}

bool operator==(const Sampler& a, const Sampler& b) {
    return a.min == b.min && a.mag == b.mag && a.mip == b.mip && a.mipmaps == b.mipmaps && a.u == b.u && a.v == b.v &&
           a.lod_bias == b.lod_bias;
}

bool operator==(const VertexAttribute& a, const VertexAttribute& b) {
    return a.slot == b.slot && a.type == b.type && a.offset == b.offset;
}

bool operator==(const VertexLayout& a, const VertexLayout& b) {
    if (a.stride != b.stride || a.count != b.count) return false;
    const uint8_t used = std::min<uint8_t>(a.count, 8);
    for (uint8_t i = 0; i < used; ++i) {
        if (!(a.attributes[i] == b.attributes[i])) return false;
    }
    return true;
}

bool operator==(const StageKey& a, const StageKey& b) {
    return a.color_op == b.color_op && a.color_arg1 == b.color_arg1 && a.color_arg2 == b.color_arg2 &&
           a.alpha_op == b.alpha_op && a.alpha_arg1 == b.alpha_arg1 && a.alpha_arg2 == b.alpha_arg2;
}

bool operator==(const ProgramKey& a, const ProgramKey& b) {
    return a.vertex == b.vertex && a.lighting == b.lighting && a.tex_source[0] == b.tex_source[0] &&
           a.tex_source[1] == b.tex_source[1] && a.tex_matrix[0] == b.tex_matrix[0] &&
           a.tex_matrix[1] == b.tex_matrix[1] && a.stages[0] == b.stages[0] && a.stages[1] == b.stages[1] &&
           a.alpha_test == b.alpha_test && a.combiners == b.combiners && a.combiner_textures == b.combiner_textures;
}

}  // namespace rhi
