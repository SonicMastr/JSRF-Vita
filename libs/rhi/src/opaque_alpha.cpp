#include "opaque_alpha.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#if defined(__ARM_NEON) && defined(__arm__)
#include <arm_neon.h>
#endif
namespace rhi::detail {
void OpaqueCounter::note(bool certificate_holds) {
    if (certificate_holds) ++certified_;
}
namespace {
// Calls on_transparent(column, row) for every 4x4 block of the level that holds a texel which is not opaque (in block
// order for a compressed level, in texel order for RGBA8, so a block may be named more than once). False, naming
// none, when the bytes are not a level of this size in a format the rule reads.
template <class OnTransparent>
bool for_each_transparent_block(TextureFormat format, uint32_t width, uint32_t height, const uint8_t* bytes,
                                size_t size, OnTransparent&& on_transparent) {
    if (!bytes || !width || !height) return false;
    if (format == TextureFormat::RGBA8) {
        const uint64_t texels = uint64_t(width) * height;
        if (texels > size / 4 || texels * 4 != size) return false;
        for (size_t i = 3, texel = 0; i < size; i += 4, ++texel)
            if (bytes[i] != 255) on_transparent(uint32_t(texel % width) / 4, uint32_t(texel / width) / 4);
        return true;
    }
    const size_t block_size = format == TextureFormat::BC1 ? 8 : 16;
    if (format != TextureFormat::BC1 && format != TextureFormat::BC2) return false;
    const uint64_t columns = (uint64_t(width) + 3) / 4;
    const uint64_t blocks = columns * ((uint64_t(height) + 3) / 4);
    if (blocks > size / block_size || blocks * block_size != size) return false;
    for (size_t offset = 0, block = 0; offset < size; offset += block_size, ++block) {
        bool transparent = false;
        if (format == TextureFormat::BC2) {
            // BC2/DXT3 explicit alpha: eight bytes contain sixteen 4-bit alphas.
            for (size_t i = 0; i < 8; ++i) transparent = transparent || bytes[offset+i] != 255;
        } else {
            // BC1/DXT1: selector 3 is transparent only when color0 <= color1.
            // Include unused texels in edge blocks; over-rejection is safe.
            const unsigned first = unsigned(bytes[offset]) | (unsigned(bytes[offset+1]) << 8);
            const unsigned second = unsigned(bytes[offset+2]) | (unsigned(bytes[offset+3]) << 8);
            if (first <= second)
                for (size_t i = 4; i < 8; ++i)
                    for (unsigned shift = 0; shift < 8; shift += 2)
                        transparent = transparent || ((bytes[offset+i] >> shift) & 3) == 3;
        }
        if (transparent) on_transparent(uint32_t(block % columns), uint32_t(block / columns));
    }
    return true;
}

// The texels [first, last] (inclusive, at most two runs) a sample of a coordinate in [low, high] can read along an axis
// of `size` texels: the bilinear pair of u * size - 0.5 with one texel of margin each side, then the address mode.
struct TexelRuns { int64_t first[2], last[2]; int count = 0; };
TexelRuns texel_runs(float low, float high, uint32_t size, AddressMode mode) {
    TexelRuns runs;
    const int64_t texels = int64_t(size);
    const int64_t begin = int64_t(std::floor(double(low) * texels - 1.5));
    const int64_t end = int64_t(std::floor(double(high) * texels + 0.5)) + 1;
    const auto whole = [&] { runs.first[0] = 0; runs.last[0] = texels - 1; runs.count = 1; return runs; };
    switch (mode) {
    case AddressMode::Clamp:
        runs.first[0] = std::min(std::max<int64_t>(begin, 0), texels - 1);
        runs.last[0] = std::min(std::max<int64_t>(end, 0), texels - 1);
        runs.count = 1;
        return runs;
    case AddressMode::Mirror:
        if (begin < 0 || end > texels - 1) return whole();   // the mirrored texels lie in the texture: take it whole
        runs.first[0] = begin; runs.last[0] = end; runs.count = 1;
        return runs;
    case AddressMode::Wrap: {
        if (end - begin + 1 >= texels) return whole();
        const int64_t start = ((begin % texels) + texels) % texels, stop = start + (end - begin);
        runs.first[0] = start; runs.last[0] = std::min(stop, texels - 1); runs.count = 1;
        if (stop > texels - 1) { runs.first[1] = 0; runs.last[1] = stop - texels; runs.count = 2; }
        return runs;
    }
    }
    return whole();
}
}  // namespace

bool opaque_texture_level(TextureFormat format, uint32_t width, uint32_t height,
                          const uint8_t* bytes, size_t size) {
    bool transparent = false;
    return for_each_transparent_block(format, width, height, bytes, size,
                                      [&](uint32_t, uint32_t) { transparent = true; }) && !transparent;
}

void TextureAlphaBlocks::update(const TextureDesc& desc, uint32_t mip, const uint8_t* bytes, size_t size) {
    if (mip >= 32 || desc.usage != TextureUsage::Sampled || mip >= desc.mip_levels) return;
    if (levels_.size() <= mip) levels_.resize(mip + 1);
    Level& level = levels_[mip];
    level = {};   // a replacement upload withdraws the previous map first
    const uint32_t width = std::max(1u, desc.width >> mip), height = std::max(1u, desc.height >> mip);
    Level map;
    map.columns = (width + 3) / 4;
    map.rows = (height + 3) / 4;
    map.words = (map.columns + 63) / 64;
    map.bits.assign(size_t(map.rows) * map.words, 0);
    const bool read = for_each_transparent_block(desc.format, width, height, bytes, size,
                                                 [&](uint32_t column, uint32_t row) {
        map.bits[size_t(row) * map.words + column / 64] |= uint64_t(1) << (column % 64);
        map.any = true;
    });
    if (!read) return;
    map.mapped = true;
    if (!map.any) map.bits.clear();   // an opaque level needs no map
    level = std::move(map);
}

bool TextureAlphaBlocks::region_possible(const TextureDesc& desc) const {
    if (desc.usage != TextureUsage::Sampled || !desc.mip_levels || desc.mip_levels > 32 || !desc.width ||
        !desc.height || levels_.size() < desc.mip_levels) return false;
    for (uint32_t mip = 0; mip < desc.mip_levels; ++mip)
        if (!levels_[mip].mapped) return false;
    return true;
}

bool TextureAlphaBlocks::all_levels_opaque(const TextureDesc& desc) const {
    if (!region_possible(desc)) return false;
    for (uint32_t mip = 0; mip < desc.mip_levels; ++mip)
        if (levels_[mip].any) return false;
    return true;
}

namespace {
// Whether any of blocks [first, last] of a row (bit c of word c / 64) is set.
bool any_block(const uint64_t* row, uint32_t first, uint32_t last) {
    for (uint32_t word = first / 64; word <= last / 64; ++word) {
        const uint32_t low = word == first / 64 ? first % 64 : 0;
        const uint32_t high = word == last / 64 ? last % 64 : 63;
        const uint64_t mask = (high == 63 ? ~uint64_t(0) : (uint64_t(1) << (high + 1)) - 1) & (~uint64_t(0) << low);
        if (row[word] & mask) return true;
    }
    return false;
}
}  // namespace

bool TextureAlphaBlocks::region_opaque(const TextureDesc& desc, const Sampler& sampler, const UvBox& box) const {
    // Every declared level, as all_opaque requires: the LOD a pixel selects is not known here.
    if (!region_possible(desc)) return false;
    if (!(box.u0 <= box.u1) || !(box.v0 <= box.v1)) return false;   // also a NaN
    // The footprint's one texel of margin covers the GPU's interpolation error only near the texture: at |u| = 64 a float
    // ulp of u is 2^-17, 1/128 of a texel of a 1024 level; at 4096 it would be a quarter texel (the M27 review).
    if (std::max({std::fabs(box.u0), std::fabs(box.u1), std::fabs(box.v0), std::fabs(box.v1)}) > 64.0f) return false;
    for (uint32_t mip = 0; mip < desc.mip_levels; ++mip) {
        const Level& level = levels_[mip];
        if (!level.any) continue;
        const uint32_t width = std::max(1u, desc.width >> mip), height = std::max(1u, desc.height >> mip);
        const TexelRuns across = texel_runs(box.u0, box.u1, width, sampler.u);
        const TexelRuns down = texel_runs(box.v0, box.v1, height, sampler.v);
        // A row's blocks [first, last] are tested 64 at a time: a draw over a whole 512x512 level reads 128 rows of two
        // words, not 16,384 blocks one by one (the render thread spent about 6 ms a frame block by block, s116).
        for (int y = 0; y < down.count; ++y)
            for (int64_t row = down.first[y] / 4; row <= down.last[y] / 4; ++row)
                for (int x = 0; x < across.count; ++x)
                    if (any_block(&level.bits[size_t(row) * level.words], uint32_t(across.first[x] / 4),
                                  uint32_t(across.last[x] / 4)))
                        return false;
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
bool cached_positive_w(float x, float y, float z, const float* transform) {
    const float xyz[3] = {x,y,z};
    float w = transform[15], magnitude = std::fabs(w);
    for (size_t i = 0; i < 3; ++i) {
        const float term = xyz[i] * transform[i*4+3];
        w += term; magnitude += std::fabs(term);
    }
    const float threshold = (magnitude + 1.0f) / 256.0f;
#if defined(__arm__)
    // Exact369 baseline opaque_alpha at 0xe78: VCMPE w,threshold leaves C=1
    // on acceptance. GCC may reverse a C++ > comparison and leave N=1.
    // Execute the same signaling comparison; never mask or restore FPSCR.
    uint32_t accepted;
    asm volatile("mov %[accepted], #0\n\t"
                 "vcmpe.f32 %[value], %[threshold]\n\t"
                 "vmrs APSR_nzcv, fpscr\n\t"
                 "it gt\n\t"
                 "movgt %[accepted], #1"
                 : [accepted] "=&r"(accepted)
                 : [value] "t"(w), [threshold] "t"(threshold)
                 : "cc");
    return accepted != 0;
#else
    return w > threshold;
#endif
}
inline bool packed_bounds(const uint8_t* vertex,float& x,float& y,float& z) {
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
    return true;
}
#if defined(__ARM_NEON) && defined(__arm__)
inline bool packed_uv_bounds(const uint8_t* vertex) {
    // An accepted raw xyz key proves only its position bounds. UV bytes may
    // differ on every hit (actual397:17882 distinct full records/17944 visits).
    const auto uv=vreinterpretq_u32_u8(vld1q_u8(vertex+12));
    const auto bad=vcgtq_u32(vandq_u32(uv,vdupq_n_u32(0x7FFFFFFFu)),vdupq_n_u32(0x45800000u));
    const auto halves=vorr_u32(vget_low_u32(bad),vget_high_u32(bad));
    return vget_lane_u32(vpmax_u32(halves,halves),0)==0;
}
#endif
bool packed_vertices(const uint8_t* begin, size_t size, const float* transform) {
    // Validate/evaluate the first vertex before allocating/initializing the
    // memo: actual397 has eight one-vertex rejections among43 packed calls.
    // All omitted setup is integer-only; preserve the original w evaluation.
    float x,y,z;
    if (!packed_bounds(begin,x,y,z) || !cached_positive_w(x,y,z,transform)) return false;
    if (size==28) return true;
    struct PositionBits { uint32_t x,y,z; };
    static_assert(sizeof(PositionBits)==12);
    const auto hash=[](const PositionBits& key) {
        const uint32_t mixed=key.x^((key.y<<11)|(key.y>>21))^((key.z<<22)|(key.z>>10));
        return (mixed*0x9E3779B1u)>>25;
    };
    PositionBits accepted[128];
    for (auto& entry:accepted) entry.x=0x7F800000u;
    PositionBits first;std::memcpy(&first,begin,sizeof first);
    accepted[hash(first)]=first;
    for (size_t offset=28;offset<size;offset+=28) {
        const uint8_t* vertex=begin+offset;
        PositionBits key;std::memcpy(&key,vertex,sizeof key);
#if defined(__ARM_NEON) && defined(__arm__)
        // Empty slots have only x initialized. Reject the +Inf sentinel before
        // any equality can read empty y/z. Other invalid keys cannot match an
        // accepted finite/bounded xyz; an unequal x short-circuits y/z loads.
        if (key.x==0x7F800000u) return false;
        const uint32_t slot=hash(key);
        if (accepted[slot].x==key.x && accepted[slot].y==key.y && accepted[slot].z==key.z) {
            if (!packed_uv_bounds(vertex)) return false;
            continue;
        }
        if (!packed_bounds(vertex,x,y,z)) return false;
#else
        // Host bounded() comparisons can affect host FP status. Preserve that
        // order; the skipped position proof applies to ARM integer NEON only.
        if (!packed_bounds(vertex,x,y,z)) return false;
        const uint32_t slot=hash(key);
        if (accepted[slot].x==key.x && accepted[slot].y==key.y && accepted[slot].z==key.z) continue;
#endif
        if (!cached_positive_w(x,y,z,transform)) return false;
        accepted[slot]=key;
    }
    return true;
}
}
bool opaque_stage_vertices(const ArenaView& arena, const DrawCall& draw) {
    return opaque_stage_vertices(arena, draw, nullptr);
}

bool opaque_stage_vertices(const ArenaView& arena, const DrawCall& draw, UvBox boxes[2]) {
    if (!opaque_stage_material(draw)) return false;
    const auto& layout = draw.layout;
    if (!layout.stride || layout.count > 8 || !draw.vertices.size || draw.vertices.size % layout.stride) return false;
    // The run: resident memory (spec M18-D4.11) or the arena.
    if (draw.vertices.resident ? !in_resident_memory(draw.vertices.resident, draw.vertices.size)
                               : draw.vertices.offset > arena.size() ||
                                     draw.vertices.size > arena.size() - draw.vertices.offset)
        return false;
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
    const uint8_t* begin = draw.vertices.resident ? draw.vertices.resident : arena.data() + draw.vertices.offset;
    const auto* uv0 = attributes[size_t(AttribSlot::Tex0)];
    const auto* uv1 = attributes[size_t(AttribSlot::Tex1)];
    // Spec M27-D3: each stage's UV box, folded over every vertex once the scan has held (a stage without UVs: (0, 0)).
    const auto fold_boxes = [&] {
        if (!boxes) return;
        for (size_t stage = 0; stage < 2; ++stage) {
            const auto* uv = attributes[size_t(AttribSlot::Tex0) + stage];
            UvBox box;
            if (uv) {
                box = {read_float(begin + uv->offset), read_float(begin + uv->offset + 4), 0, 0};
                box.u1 = box.u0; box.v1 = box.v0;
                for (size_t offset = layout.stride; offset < draw.vertices.size; offset += layout.stride) {
                    const float u = read_float(begin + offset + uv->offset);
                    const float v = read_float(begin + offset + uv->offset + 4);
                    box.u0 = std::min(box.u0, u); box.u1 = std::max(box.u1, u);
                    box.v0 = std::min(box.v0, v); box.v1 = std::max(box.v1, v);
                }
            }
            boxes[stage] = box;
        }
    };
    if (layout.stride == 28 && layout.count == 3 && !diffuse &&
        position->type == AttribType::Float3 && position->offset == 0 &&
        uv0 && uv0->type == AttribType::Float2 && uv0->offset == 12 &&
        uv1 && uv1->type == AttribType::Float2 && uv1->offset == 20) {
        if (!packed_vertices(begin,draw.vertices.size,transform)) return false;
        fold_boxes();
        return true;
    }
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
    fold_boxes();
    return true;
}

bool summarize_stage_run(const ArenaView& arena, const DrawCall& draw, RunSummary& out) {
    const auto& layout = draw.layout;
    if (!layout.stride || layout.count > 8 || !draw.vertices.size || draw.vertices.size % layout.stride) return false;
    if (draw.vertices.resident ? !in_resident_memory(draw.vertices.resident, draw.vertices.size)
                               : draw.vertices.offset > arena.size() ||
                                     draw.vertices.size > arena.size() - draw.vertices.offset)
        return false;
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
    const VertexAttribute* uvs[2] = {attributes[size_t(AttribSlot::Tex0)], attributes[size_t(AttribSlot::Tex1)]};
    for (const auto* uv : uvs)
        if (uv && uv->type != AttribType::Float2 && uv->type != AttribType::Float3 && uv->type != AttribType::Float4)
            return false;
    const uint8_t* begin = draw.vertices.resident ? draw.vertices.resident : arena.data() + draw.vertices.offset;
    RunSummary summary;
    bool first = true;
    for (size_t offset = 0; offset < draw.vertices.size; offset += layout.stride) {
        const uint8_t* vertex = begin + offset;
        if (diffuse && vertex[diffuse->offset + 3] != 255) return false;
        for (size_t component = 0; component < 3; ++component) {
            const float value = read_float(vertex + position->offset + component * 4);
            if (!bounded(value, 1000000)) return false;
            summary.low[component] = first ? value : std::min(summary.low[component], value);
            summary.high[component] = first ? value : std::max(summary.high[component], value);
        }
        for (size_t stage = 0; stage < 2; ++stage) {
            if (!uvs[stage]) continue;
            const float u = read_float(vertex + uvs[stage]->offset), v = read_float(vertex + uvs[stage]->offset + 4);
            if (!bounded(u, 4096) || !bounded(v, 4096)) return false;
            UvBox& box = summary.boxes[stage];
            if (first) box = {u, v, u, v};
            box.u0 = std::min(box.u0, u); box.u1 = std::max(box.u1, u);
            box.v0 = std::min(box.v0, v); box.v1 = std::max(box.v1, v);
        }
        first = false;
    }
    out = summary;
    return true;
}

bool summary_certifies(const RunSummary& summary, const DrawCall& draw) {
    if (!opaque_stage_material(draw)) return false;
    for (size_t stage = 0; stage < 2; ++stage)
        if (!bounded(draw.textures[stage].sampler.lod_bias, 16)) return false;
    const float* transform = draw.vertex_uniforms.world_view_proj;
    for (size_t i = 0; i < 16; ++i) if (!bounded(transform[i], 1000000)) return false;
    double least_w = 0, greatest_magnitude = 0;
    for (int corner = 0; corner < 8; ++corner) {
        double w = transform[15], magnitude = std::fabs(double(transform[15]));
        for (int axis = 0; axis < 3; ++axis) {
            const double x = (corner >> axis & 1) ? summary.high[axis] : summary.low[axis];
            const double term = x * transform[axis * 4 + 3];
            w += term; magnitude += std::fabs(term);
        }
        least_w = corner ? std::min(least_w, w) : w;
        greatest_magnitude = std::max(greatest_magnitude, magnitude);
    }
    return least_w > (greatest_magnitude + 1.0) / 256.0;
}
}
