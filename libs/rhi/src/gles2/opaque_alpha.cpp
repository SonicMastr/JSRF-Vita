#include "gles2/opaque_alpha.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#if defined(__ARM_NEON) && defined(__arm__)
#include <arm_neon.h>
#endif
namespace rhi::gles2 {
bool opaque_texture_level(TextureFormat format, uint32_t width, uint32_t height,
                          const uint8_t* bytes, size_t size) {
    if (!bytes || !width || !height) return false;
    if (format == TextureFormat::RGBA8) {
        const uint64_t texels = uint64_t(width) * height;
        if (texels > size / 4 || texels * 4 != size) return false;
        for (size_t i = 3; i < size; i += 4) if (bytes[i] != 255) return false;
        return true;
    }
    const size_t block_size = format == TextureFormat::BC1 ? 8 : 16;
    if (format != TextureFormat::BC1 && format != TextureFormat::BC2) return false;
    const uint64_t blocks = ((uint64_t(width) + 3) / 4) * ((uint64_t(height) + 3) / 4);
    if (blocks > size / block_size || blocks * block_size != size) return false;
    for (size_t offset = 0; offset < size; offset += block_size) {
        if (format == TextureFormat::BC2) {
            // BC2/DXT3 explicit alpha: eight bytes contain sixteen 4-bit alphas.
            for (size_t i = 0; i < 8; ++i) if (bytes[offset+i] != 255) return false;
        } else {
            // BC1/DXT1: selector 3 is transparent only when color0 <= color1.
            // Include unused texels in edge blocks; over-rejection is safe.
            const unsigned first = unsigned(bytes[offset]) | (unsigned(bytes[offset+1]) << 8);
            const unsigned second = unsigned(bytes[offset+2]) | (unsigned(bytes[offset+3]) << 8);
            if (first <= second)
                for (size_t i = 4; i < 8; ++i)
                    for (unsigned shift = 0; shift < 8; shift += 2)
                        if (((bytes[offset+i] >> shift) & 3) == 3) return false;
        }
    }
    return true;
}
void TextureAlphaLevels::update(const TextureDesc& desc, uint32_t mip, const uint8_t* bytes, size_t size) {
    if (mip >= 32) return;
    const uint32_t bit = uint32_t(1) << mip;
    opaque &= ~bit; // A replacement upload invalidates the previous certificate first.
    if (desc.usage == TextureUsage::Sampled && mip < desc.mip_levels &&
        opaque_texture_level(desc.format, std::max(1u,desc.width >> mip),
                             std::max(1u,desc.height >> mip),bytes,size)) opaque |= bit;
}
bool TextureAlphaLevels::all_opaque(const TextureDesc& desc) const {
    if (desc.usage != TextureUsage::Sampled || !desc.mip_levels || desc.mip_levels > 32 ||
        !desc.width || !desc.height) return false;
    const uint32_t required = desc.mip_levels == 32 ? ~uint32_t(0) : (uint32_t(1) << desc.mip_levels) - 1;
    // Require every declared level, even if apply_sampler disables mips for
    // an incomplete chain. This also covers a texture shared by two samplers.
    return (opaque & required) == required;
}
bool opaque_stage_material(const DrawCall& draw) {
    const auto& key = draw.program;
    if (key.vertex != VertexMode::FixedFunction || key.combiners || key.lighting ||
        key.tex_matrix[0] || key.tex_matrix[1] || key.tex_source[0] != TexSource::UV0 ||
        key.tex_source[1] != TexSource::UV1 || key.alpha_test != CompareFunc::Greater ||
        !std::isfinite(draw.pixel_uniforms.alpha_ref) || draw.pixel_uniforms.alpha_ref < 0 ||
        draw.pixel_uniforms.alpha_ref > 0.5f) return false;
    for (int i = 0; i < 2; ++i) {
        const auto& stage = key.stages[i];
        const StageArg second = i ? StageArg::Current : StageArg::Diffuse;
        if (stage.color_op != StageOp::Modulate || stage.alpha_op != StageOp::Modulate ||
            stage.color_arg1 != StageArg::Texture || stage.alpha_arg1 != StageArg::Texture ||
            stage.color_arg2 != second || stage.alpha_arg2 != second) return false;
    }
    return true;
}
namespace {
bool bounded(float value, float limit) { return std::isfinite(value) && std::fabs(value) <= limit; }
float read_float(const uint8_t* bytes) { float value; std::memcpy(&value,bytes,sizeof value); return value; }
size_t attribute_size(AttribType type) {
    switch (type) {
        case AttribType::Float1: return 4;
        case AttribType::Float2: return 8;
        case AttribType::Float3: return 12;
        case AttribType::Float4: return 16;
        case AttribType::UByte4Norm: return 4;
    }
    return 0;
}
bool positive_w(float x, float y, float z, const float* transform) {
    const float xyz[3] = {x,y,z};
    float w = transform[15], magnitude = std::fabs(w);
    for (size_t i = 0; i < 3; ++i) {
        const float term = xyz[i] * transform[i*4+3];
        w += term; magnitude += std::fabs(term);
    }
    return w > (magnitude + 1.0f) / 256.0f;
}
bool packed_vertices(const uint8_t* begin, size_t size, const float* transform) {
    for (size_t offset = 0; offset < size; offset += 28) {
        const uint8_t* vertex = begin + offset;
        float x, y, z;
#if defined(__ARM_NEON) && defined(__arm__)
        // The census's Float3/Float2/Float2 record is exactly 28 bytes
        // (2026-10-12-m16-opaque-scan.md).
        // These byte loads overlap UV0.x but never read beyond the record;
        // no aligned float pointer or NEON floating arithmetic is needed.
        const auto position = vreinterpretq_f32_u8(vld1q_u8(vertex));
        const auto uv = vreinterpretq_u32_u8(vld1q_u8(vertex+12));
        const auto absolute = vdupq_n_u32(0x7FFFFFFFu); // IEEE float32 sign mask.
        // Positive float32 bit order is monotone. These are the exact bits
        // of 1e6 and 4096; infinities and every NaN exceed either bound.
        auto bad = vcgtq_u32(vandq_u32(vreinterpretq_u32_f32(position),absolute),vdupq_n_u32(0x49742400u));
        bad = vorrq_u32(bad,vcgtq_u32(vandq_u32(uv,absolute),vdupq_n_u32(0x45800000u)));
        const auto halves = vorr_u32(vget_low_u32(bad),vget_high_u32(bad));
        if (vget_lane_u32(vpmax_u32(halves,halves),0)) return false;
        x = vgetq_lane_f32(position,0); y = vgetq_lane_f32(position,1); z = vgetq_lane_f32(position,2);
#else
        x = read_float(vertex); y = read_float(vertex+4); z = read_float(vertex+8);
        if (!bounded(x,1000000) || !bounded(y,1000000) || !bounded(z,1000000)) return false;
        for (size_t i = 0; i < 4; ++i) if (!bounded(read_float(vertex+12+i*4),4096)) return false;
#endif
        if (!positive_w(x,y,z,transform)) return false;
    }
    return true;
}
}
bool opaque_stage_vertices(const std::vector<uint8_t>& arena, const DrawCall& draw) {
    if (!opaque_stage_material(draw)) return false;
    const auto& layout = draw.layout;
    if (!layout.stride || layout.count > 8 || !draw.vertices.size ||
        draw.vertices.size % layout.stride || draw.vertices.offset > arena.size() ||
        draw.vertices.size > arena.size() - draw.vertices.offset) return false;
    const VertexAttribute* attributes[9]{};
    for (uint8_t i = 0; i < layout.count; ++i) {
        const auto& attribute = layout.attributes[i];
        const size_t slot = size_t(attribute.slot), size = attribute_size(attribute.type);
        if (slot >= 9 || attributes[slot] || !size || attribute.offset > layout.stride ||
            size > size_t(layout.stride - attribute.offset)) return false;
        attributes[slot] = &attribute;
    }
    const auto* position = attributes[size_t(AttribSlot::Position)];
    const auto* diffuse = attributes[size_t(AttribSlot::Diffuse)];
    if (!position || (position->type != AttribType::Float3 && position->type != AttribType::Float4) ||
        (diffuse && diffuse->type != AttribType::UByte4Norm)) return false;
    for (size_t stage = 0; stage < 2; ++stage) {
        const auto* uv = attributes[size_t(AttribSlot::Tex0) + stage];
        if (uv && uv->type != AttribType::Float2 && uv->type != AttribType::Float3 &&
            uv->type != AttribType::Float4) return false;
        if (!bounded(draw.textures[stage].sampler.lod_bias,16)) return false;
    }
    const float* transform = draw.vertex_uniforms.world_view_proj;
    for (size_t i = 0; i < 16; ++i) if (!bounded(transform[i],1000000)) return false;
    const uint8_t* begin = arena.data() + draw.vertices.offset;
    const auto* uv0 = attributes[size_t(AttribSlot::Tex0)];
    const auto* uv1 = attributes[size_t(AttribSlot::Tex1)];
    if (layout.stride == 28 && layout.count == 3 && !diffuse &&
        position->type == AttribType::Float3 && position->offset == 0 &&
        uv0 && uv0->type == AttribType::Float2 && uv0->offset == 12 &&
        uv1 && uv1->type == AttribType::Float2 && uv1->offset == 20)
        return packed_vertices(begin,draw.vertices.size,transform);
    for (size_t offset = 0; offset < draw.vertices.size; offset += layout.stride) {
        const uint8_t* vertex = begin + offset;
        if (diffuse && vertex[diffuse->offset+3] != 255) return false;
        float xyz[3];
        for (size_t component = 0; component < 3; ++component) {
            xyz[component] = read_float(vertex + position->offset + component*4);
            if (!bounded(xyz[component],1000000)) return false;
        }
        // fixed.vert.glsl uses (xyz,1), including for Float4 positions. Bound
        // cancellation in w by much more than seven highp roundings (ES1.00
        // section 4.5.2, relative precision 2^-16). Bounds prevent overflow;
        // positive w keeps constant alpha interpolation and finite UVs safe.
        if (!positive_w(xyz[0],xyz[1],xyz[2],transform)) return false;
        for (size_t stage = 0; stage < 2; ++stage) {
            const auto* uv = attributes[size_t(AttribSlot::Tex0)+stage];
            if (uv)
                for (size_t component = 0; component < 2; ++component)
                    if (!bounded(read_float(vertex+uv->offset+component*4),4096)) return false;
        }
    }
    return true;
}
}
