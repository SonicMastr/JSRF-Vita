#include "program_keys.h"

#include <algorithm>

#include <rhi/vertex_payload.h>

#include "gles2/direct_reads.h"

namespace rhi::gxm::m17 {
namespace {

// ---------------------------------------------------------------------------------------------------------------
// Canonical encoding (program_keys.h documents the layout).

void put_u8(std::vector<uint8_t>& out, uint32_t value) { out.push_back(uint8_t(value)); }
void put_u32(std::vector<uint8_t>& out, uint32_t value) {
    for (int shift = 0; shift < 32; shift += 8) out.push_back(uint8_t(value >> shift));
}

// The flags byte of one stage's read bits.
uint8_t read_flags(const StageReadBits& bits) {
    return uint8_t((bits.unit_q ? 1u : 0u) | (bits.fold_u ? 2u : 0u) | (bits.fold_v ? 4u : 0u));
}

// ---------------------------------------------------------------------------------------------------------------
// Derivation helpers.

bool is_d3dcolor(const VertexAttribute& attribute) { return attribute.type == AttribType::UByte4Norm; }

FixedVertexKey make_fixed_vertex_key(const DrawCall& draw) {
    FixedVertexKey key;
    const ProgramKey& program = draw.program;
    key.mode = program.vertex;
    key.points = draw.prim == Prim::PointList;
    if (program.vertex == VertexMode::FixedFunction) {
        key.lighting = program.lighting;
        key.tex_source[0] = program.tex_source[0];
        key.tex_source[1] = program.tex_source[1];
        key.tex_matrix[0] = program.tex_matrix[0];
        key.tex_matrix[1] = program.tex_matrix[1];
    } else {
        // Pre-transformed: no lighting and no matrices, and a stage reads UV1 when its source is UV1 and UV0 for any
        // other source (M17-D9a, plan ruling R8). Everything else is not in the program, so it is not in the key.
        for (int stage = 0; stage < 2; ++stage)
            key.tex_source[stage] = program.tex_source[stage] == TexSource::UV1 ? TexSource::UV1 : TexSource::UV0;
    }
    for (uint8_t i = 0; i < draw.layout.count; ++i) {
        const VertexAttribute& attribute = draw.layout.attributes[i];
        if (attribute.slot == AttribSlot::Diffuse) key.diffuse_d3dcolor = is_d3dcolor(attribute);
        else if (attribute.slot == AttribSlot::Specular) key.specular_d3dcolor = is_d3dcolor(attribute);
        else if (attribute.slot == AttribSlot::PointSize) key.point_size_input = true;
    }
    return key;
}

uint8_t bit_of(int stage) { return uint8_t(1u << stage); }

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// Keys.

bool operator==(const VertexProgramKey& a, const VertexProgramKey& b) {
    if (a.family != b.family) return false;
    if (a.family == Family::FixedVertex) return a.fixed == b.fixed;
    return a.lowering == b.lowering && a.points == b.points && a.xvs == b.xvs;
}

bool operator==(const FragmentProgramKey& a, const FragmentProgramKey& b) {
    if (a.family != b.family || a.reads != b.reads || a.certified_alpha != b.certified_alpha) return false;
    return a.family == Family::Stage ? a.stage == b.stage : a.combiner == b.combiner;
}

std::vector<uint8_t> encode_key(const VertexProgramKey& key) {
    std::vector<uint8_t> out;
    put_u8(out, uint32_t(key.family));
    if (key.family == Family::FixedVertex) {
        const FixedVertexKey& fixed = key.fixed;
        put_u8(out, uint32_t(fixed.mode));
        put_u8(out, fixed.lighting);
        put_u8(out, uint32_t(fixed.tex_source[0]));
        put_u8(out, uint32_t(fixed.tex_source[1]));
        put_u8(out, fixed.tex_matrix[0]);
        put_u8(out, fixed.tex_matrix[1]);
        put_u8(out, fixed.diffuse_d3dcolor);
        put_u8(out, fixed.specular_d3dcolor);
        put_u8(out, fixed.point_size_input);
        put_u8(out, fixed.points);
        return out;
    }
    put_u8(out, uint32_t(key.lowering));
    put_u8(out, key.points);
    put_u32(out, uint32_t(key.xvs.size()));
    for (const uint32_t word : key.xvs) put_u32(out, word);
    return out;
}

std::vector<uint8_t> encode_key(const FragmentProgramKey& key) {
    std::vector<uint8_t> out;
    put_u8(out, uint32_t(key.family));
    put_u8(out, uint32_t(key.certified_alpha));
    for (const StageReadBits& bits : key.reads) {
        put_u8(out, uint32_t(bits.bias));
        put_u8(out, read_flags(bits));
    }
    if (key.family == Family::Stage) {
        put_u8(out, key.stage.lod_free);
        out.insert(out.end(), key.stage.values.begin(), key.stage.values.end());
    } else {
        put_u8(out, key.combiner.lod_free);
        put_u8(out, key.combiner.unit_q);
        for (const uint32_t word : key.combiner.words) put_u32(out, word);
    }
    return out;
}

uint64_t hash_bytes(const uint8_t* bytes, size_t size) {
    uint64_t hash = 0xcbf29ce484222325ull;   // FNV-1a 64 offset basis
    for (size_t i = 0; i < size; ++i) hash = (hash ^ bytes[i]) * 0x100000001b3ull;
    return hash;
}

bool has_whole_mip_chain(const TextureDesc& desc) {
    uint32_t levels = 1;
    for (uint32_t side = std::max(desc.width, desc.height); side > 1; side /= 2) ++levels;
    return desc.mip_levels >= levels;
}

// ---------------------------------------------------------------------------------------------------------------
// The deriver's texture state.

void KeyDeriver::create(const TextureCreate& create) { textures_[create.id] = Texture{create.desc, {}}; }

void KeyDeriver::update(const FrameList& frame, const TextureUpdate& update) {
    const auto found = textures_.find(update.id);
    if (found == textures_.end()) return;
    found->second.alpha.update(found->second.desc, update.mip, frame.texture_bytes(update), update.data.size);
}

void KeyDeriver::destroy(TextureId id) { textures_.erase(id); }

const KeyDeriver::Texture* KeyDeriver::find(TextureId id) const {
    const auto found = textures_.find(id);
    return found == textures_.end() ? nullptr : &found->second;
}

void KeyDeriver::apply_texture_commands(const FrameList& frame) {
    walk(frame, [](const DrawCall&) {});
}

// ---------------------------------------------------------------------------------------------------------------
// Derivation.

SamplerWords KeyDeriver::sampler_words(const DrawCall& draw, int stage, bool compat) const {
    const TextureBinding& binding = draw.textures[stage];
    Sampler sampler = binding.sampler;
    // GLES2 keeps filters in the texture, so a texture bound at two stages samples with the last of their samplers
    // (the order the backend binds in; direct_reads.cpp lod_free_stages does the same). GXM takes each binding's own.
    if (compat && binding.texture != 0)
        for (int later = stage + 1; later < 4; ++later)
            if (draw.textures[later].texture == binding.texture) sampler = draw.textures[later].sampler;
    const bool white = binding.texture == 0;
    const Texture* texture = white ? nullptr : find(binding.texture);
    if (!texture) return make_sampler_words(sampler, 1, false, false, white);
    const TextureDesc& desc = texture->desc;
    const bool target = desc.usage == TextureUsage::ColorTarget;
    // GLES2 samples level 0 only of a chain that does not reach 1x1 (gl_formats.cpp gl_min_filter).
    const bool level0 = compat && !target && !has_whole_mip_chain(desc);
    return make_sampler_words(sampler, desc.mip_levels, level0, target, false);
}

bool KeyDeriver::alpha_certified(const FrameList& frame, const DrawCall& draw) const {
    // The conditions of gles2_backend.cpp's `opaque`, in its order: cheap material test first, the vertex scan last.
    for (int i = 0; i < draw.layout.count; ++i)
        if (draw.layout.attributes[i].slot == AttribSlot::PointSize) return false;
    if (!detail::opaque_stage_material(draw)) return false;
    for (int stage = 0; stage < 2; ++stage) {
        const TextureId id = draw.textures[stage].texture;
        if (id == 0) continue;   // the 1x1 opaque white texture
        const Texture* texture = find(id);
        if (!texture || !texture->alpha.all_opaque(texture->desc)) return false;
    }
    return detail::opaque_stage_vertices(frame.arena(), draw);
}

VertexProgramKey KeyDeriver::vertex_key(const DrawCall& draw) const {
    VertexProgramKey key;
    key.points = draw.prim == Prim::PointList;
    if (draw.program.vertex == VertexMode::Nv2a) {
        key.family = Family::Nv2aVertex;
        // A draw without vertex data cannot occur in a valid frame; it gets an empty program no bank holds.
        if (draw.vertex_data) {
            key.xvs = draw.vertex_data->shader().microcode();
            key.lowering = draw.vertex_data->lowering().arithmetic == xshader::VertexArithmetic::Bounded ?
                Lowering::Bounded : Lowering::Strict;
        }
    } else {
        key.family = Family::FixedVertex;
        key.fixed = make_fixed_vertex_key(draw);
    }
    return key;
}

FragmentProgramKey KeyDeriver::fragment_key(const FrameList& frame, const DrawCall& draw, bool compat) const {
    FragmentProgramKey key;
    uint8_t sampled = 0;     // stages whose texture the source reads
    uint8_t projected = 0;   // of those, the stages that divide by w (combiner PROJECT2D)
    uint8_t unit_w = 0;      // stages whose vertex program never writes oTn.w
    if (draw.program.combiners) {
        key.family = Family::Combiner;
        key.combiner = gles2::make_combiner_key(draw);
        key.certified_alpha = draw.program.alpha_test;
        // set_direct_reads keeps only the bits of stages the key samples (or divides), so asking for all of them
        // returns those masks. The probe is discarded: NativeCg's keys carry their read bits in `reads`.
        gles2::CombinerKey probe = key.combiner;
        gles2::set_direct_reads(probe, 0x0F, 0x0F);
        sampled = probe.lod_free;
        projected = probe.unit_q;
        // Only an NV2A program's w is known. A fixed-function vertex program may emit any w (a texture matrix gives
        // w = 0), so its divide stays (M17-D8).
        if (draw.program.vertex == VertexMode::Nv2a && draw.vertex_data)
            unit_w = gles2::unwritten_texture_w(draw.vertex_data->shader().program());
    } else {
        key.family = Family::Stage;
        key.stage = gles2::make_stage_key(draw.program);
        key.certified_alpha = alpha_certified(frame, draw) ? CompareFunc::Always : draw.program.alpha_test;
        key.stage.values.back() = uint8_t(key.certified_alpha);
        gles2::StageProgramKey probe = key.stage;
        gles2::set_direct_reads(probe, 0x0F);
        sampled = probe.lod_free;
    }
    for (int stage = 0; stage < 4; ++stage) {
        if ((sampled & bit_of(stage)) == 0) continue;
        const SamplerWords words = sampler_words(draw, stage, compat);
        StageReadBits& bits = key.reads[stage];
        bits.bias = words.bias_form;
        bits.fold_u = words.fold_u;
        bits.fold_v = words.fold_v;
        bits.unit_q = (projected & unit_w & bit_of(stage)) != 0;
    }
    return key;
}

DrawKeys KeyDeriver::derive(const FrameList& frame, const DrawCall& draw, bool compat) const {
    DrawKeys keys;
    keys.vertex = vertex_key(draw);
    if (keys.vertex.family == Family::Nv2aVertex && keys.vertex.lowering == Lowering::Bounded) {
        keys.strict_fallback = keys.vertex;
        keys.strict_fallback->lowering = Lowering::Strict;
    }
    keys.fragment = fragment_key(frame, draw, compat);
    return keys;
}

}  // namespace rhi::gxm::m17
