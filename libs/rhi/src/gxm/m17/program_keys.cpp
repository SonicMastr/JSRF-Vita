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

FixedVertexKey make_fixed_vertex_key(const DrawCall& draw, bool compat) {
    FixedVertexKey key;
    const ProgramKey& program = draw.program;
    key.mode = program.vertex;
    key.points = draw.prim == Prim::PointList;
    // The fragment family fragment_key derives: a stage program unless the draw runs the combiners.
    key.stage_fragment = !program.combiners;
    if (program.vertex == VertexMode::FixedFunction) {
        key.lighting = program.lighting;
        key.tex_source[0] = program.tex_source[0];
        key.tex_source[1] = program.tex_source[1];
        key.tex_matrix[0] = program.tex_matrix[0];
        key.tex_matrix[1] = program.tex_matrix[1];
        // M17-D1 "vertex arithmetic": compat draws with the twin compiled as GLES2's program is (fixed_vertex_key.h).
        key.gles2_arithmetic = compat;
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
    return a.lowering == b.lowering && a.points == b.points && a.gles2_arithmetic == b.gles2_arithmetic &&
           a.xvs == b.xvs;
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
        put_u8(out, fixed.stage_fragment);
        put_u8(out, fixed.gles2_arithmetic);
        return out;
    }
    put_u8(out, uint32_t(key.lowering));
    put_u8(out, key.points);
    put_u8(out, key.gles2_arithmetic);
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

// ---------------------------------------------------------------------------------------------------------------
// Decoding. The reader is told how many bytes are left before each read and every enumerated byte is checked against
// its range, so any byte string is either a key encode_key could have written or a refusal.

namespace {

class Reader {
public:
    explicit Reader(const std::vector<uint8_t>& bytes) : bytes_(bytes) {}
    size_t remaining() const { return bytes_.size() - at_; }
    bool at_end() const { return remaining() == 0; }
    // The caller checked remaining() first.
    uint8_t u8() { return bytes_[at_++]; }
    uint32_t u32() {
        uint32_t value = 0;
        for (int shift = 0; shift < 32; shift += 8) value |= uint32_t(bytes_[at_++]) << shift;
        return value;
    }
    // A byte that must be 0 or 1; any other value clears `ok`.
    bool flag(bool& ok) {
        const uint8_t value = u8();
        if (value > 1) ok = false;
        return value == 1;
    }

private:
    const std::vector<uint8_t>& bytes_;
    size_t at_ = 0;
};

bool decode_fixed(Reader& in, VertexProgramKey& key) {
    // mode, lighting, tex_source[2], tex_matrix[2], diffuse_d3dcolor, specular_d3dcolor, point_size_input, points,
    // stage_fragment, gles2_arithmetic
    if (in.remaining() != 12) return false;
    bool ok = true;
    FixedVertexKey& fixed = key.fixed;
    const uint8_t mode = in.u8();
    if (mode > uint8_t(VertexMode::PreTransformed)) return false;   // Nv2a is the other family
    fixed.mode = VertexMode(mode);
    fixed.lighting = in.flag(ok);
    for (TexSource& source : fixed.tex_source) {
        const uint8_t value = in.u8();
        if (value > uint8_t(TexSource::CameraSpaceNormal)) return false;
        source = TexSource(value);
    }
    for (bool& matrix : fixed.tex_matrix) matrix = in.flag(ok);
    fixed.diffuse_d3dcolor = in.flag(ok);
    fixed.specular_d3dcolor = in.flag(ok);
    fixed.point_size_input = in.flag(ok);
    fixed.points = in.flag(ok);
    fixed.stage_fragment = in.flag(ok);
    fixed.gles2_arithmetic = in.flag(ok);
    key.points = fixed.points;
    return ok;
}

bool decode_nv2a(Reader& in, VertexProgramKey& key) {
    if (in.remaining() < 7) return false;   // lowering, points, gles2_arithmetic, word count
    bool ok = true;
    const uint8_t lowering = in.u8();
    if (lowering > uint8_t(Lowering::Native)) return false;
    key.lowering = Lowering(lowering);
    key.points = in.flag(ok);
    key.gles2_arithmetic = in.flag(ok);
    if (!ok) return false;
    const uint32_t count = in.u32();
    // The count must account for exactly the rest of the bytes; checked before anything is allocated.
    if (uint64_t(count) * 4 != in.remaining()) return false;
    key.xvs.resize(count);
    for (uint32_t& word : key.xvs) word = in.u32();
    return true;
}

}  // namespace

bool decode_key(const std::vector<uint8_t>& bytes, VertexProgramKey& key) {
    Reader in(bytes);
    if (in.remaining() < 1) return false;
    VertexProgramKey decoded;
    const uint8_t family = in.u8();
    if (family == uint8_t(Family::FixedVertex)) {
        decoded.family = Family::FixedVertex;
        if (!decode_fixed(in, decoded)) return false;
    } else if (family == uint8_t(Family::Nv2aVertex)) {
        decoded.family = Family::Nv2aVertex;
        if (!decode_nv2a(in, decoded)) return false;
    } else {
        return false;
    }
    if (!in.at_end()) return false;
    key = std::move(decoded);
    return true;
}

bool decode_key(const std::vector<uint8_t>& bytes, FragmentProgramKey& key) {
    Reader in(bytes);
    // family, certified_alpha, four times (bias, flags): ten bytes before the family's own part.
    if (in.remaining() < 10) return false;
    FragmentProgramKey decoded;
    const uint8_t family = in.u8();
    if (family != uint8_t(Family::Combiner) && family != uint8_t(Family::Stage)) return false;
    decoded.family = Family(family);
    const uint8_t alpha = in.u8();
    if (alpha > uint8_t(CompareFunc::Always)) return false;
    decoded.certified_alpha = CompareFunc(alpha);
    for (StageReadBits& bits : decoded.reads) {
        const uint8_t bias = in.u8();
        const uint8_t flags = in.u8();
        if (bias > uint8_t(BiasForm::ShaderBias) || flags > 7) return false;
        bits.bias = BiasForm(bias);
        bits.unit_q = (flags & 1) != 0;
        bits.fold_u = (flags & 2) != 0;
        bits.fold_v = (flags & 4) != 0;
    }
    if (decoded.family == Family::Stage) {
        // lod_free, the 13 stage values
        if (in.remaining() != 1 + decoded.stage.values.size()) return false;
        decoded.stage.lod_free = in.u8();
        for (uint8_t& value : decoded.stage.values) value = in.u8();
    } else {
        // lod_free, unit_q, the 42 words
        if (in.remaining() != 2 + decoded.combiner.words.size() * 4) return false;
        decoded.combiner.lod_free = in.u8();
        decoded.combiner.unit_q = in.u8();
        for (uint32_t& word : decoded.combiner.words) word = in.u32();
    }
    key = std::move(decoded);
    return true;
}

std::string key_hex(const std::vector<uint8_t>& bytes) {
    static const char digits[] = "0123456789abcdef";
    std::string text;
    text.reserve(bytes.size() * 2);
    for (const uint8_t byte : bytes) {
        text += digits[byte >> 4];
        text += digits[byte & 15];
    }
    return text;
}

bool parse_key_hex(const std::string& hex, std::vector<uint8_t>& bytes) {
    if (hex.size() % 2 != 0) return false;
    auto nibble = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    std::vector<uint8_t> parsed;
    parsed.reserve(hex.size() / 2);
    for (size_t i = 0; i < hex.size(); i += 2) {
        const int high = nibble(hex[i]), low = nibble(hex[i + 1]);
        if (high < 0 || low < 0) return false;
        parsed.push_back(uint8_t(high << 4 | low));
    }
    bytes = std::move(parsed);
    return true;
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

void KeyDeriver::create(const TextureCreate& create) { textures_[create.id] = Texture{create.desc, {}, {}}; }

void KeyDeriver::update(const FrameList& frame, const TextureUpdate& update) {
    Texture* found = textures_.find(update.id);
    if (!found) return;
    found->alpha.update(found->desc, update.mip, frame.texture_bytes(update), update.data.size);
    found->blocks.update(found->desc, update.mip, frame.texture_bytes(update), update.data.size);   // M27-D3
}

void KeyDeriver::destroy(TextureId id) { textures_.erase(id); }

const KeyDeriver::Texture* KeyDeriver::find(TextureId id) const {
    return textures_.find(id);
}

void KeyDeriver::apply_uploads(const FrameList& frame) {
    for (const TextureCreate& created : frame.texture_creates()) create(created);
    for (const TextureUpdate& updated : frame.texture_updates()) update(frame, updated);
}

void KeyDeriver::apply_destroys(const FrameList& frame) {
    for (const TextureId id : frame.texture_destroys()) destroy(id);
}

void KeyDeriver::apply_texture_commands(const FrameList& frame) {
    walk(frame, [](const DrawCall&) {});
}

// ---------------------------------------------------------------------------------------------------------------
// Derivation.

SamplerWords draw_sampler_words(const DrawCall& draw, int stage, bool compat, const TextureDesc* desc) {
    const TextureBinding& binding = draw.textures[stage];
    Sampler sampler = binding.sampler;
    // GLES2 keeps filters and addressing in the texture, so a texture bound at two stages samples with the last of their
    // samplers (the order the backend binds in; direct_reads.cpp lod_free_stages does the same). GXM takes each
    // binding's own. The LOD bias is not texture state on GLES2: each stage has its own shader uniform
    // (program_inputs.cpp lod_bias_inputs), so the stage keeps its own bias in both modes.
    if (compat && binding.texture != 0)
        for (int later = stage + 1; later < 4; ++later)
            if (draw.textures[later].texture == binding.texture) {
                sampler = draw.textures[later].sampler;
                sampler.lod_bias = binding.sampler.lod_bias;
            }
    const bool white = binding.texture == 0;
    if (!desc || white) return make_sampler_words(sampler, 1, false, false, white);
    const bool target = desc->usage == TextureUsage::ColorTarget;
    // GLES2 samples level 0 only of a chain that does not reach 1x1 (gles2/gl_formats.cpp gl_min_filter).
    const bool level0 = compat && !target && !has_whole_mip_chain(*desc);
    return make_sampler_words(sampler, desc->mip_levels, level0, target, false);
}

SamplerWords KeyDeriver::sampler_words(const DrawCall& draw, int stage, bool compat) const {
    const Texture* texture = draw.textures[stage].texture == 0 ? nullptr : find(draw.textures[stage].texture);
    return draw_sampler_words(draw, stage, compat, texture ? &texture->desc : nullptr);
}

bool KeyDeriver::alpha_certified(const FrameList& frame, const DrawCall& draw, bool compat) const {
    // The conditions of gles2_backend.cpp's `opaque`, in its order: cheap material test first, the vertex scan last.
    for (int i = 0; i < draw.layout.count; ++i)
        if (draw.layout.attributes[i].slot == AttribSlot::PointSize) return false;
    if (!detail::opaque_stage_material(draw)) return false;
    // A texture opaque at every level certifies whatever the draw samples; one with cut-outs only the region its UVs
    // reach (spec M27-D3), which the vertex scan's UV boxes bound.
    const Texture* regional[2] = {};
    for (int stage = 0; stage < 2; ++stage) {
        const TextureId id = draw.textures[stage].texture;
        if (id == 0) continue;   // the 1x1 opaque white texture
        const Texture* texture = find(id);
        if (!texture) return false;
        if (texture->alpha.all_opaque(texture->desc)) continue;
        // Under compat a texture bound at two stages is sampled with the later stage's addressing at both (M17-D1,
        // draw_sampler_words), which the stage's own sampler does not show: compat certifies whole textures only.
        if (compat || !texture->blocks.region_possible(texture->desc)) return false;
        regional[stage] = texture;
    }
    if (!regional[0] && !regional[1]) return detail::opaque_stage_vertices(frame.arena(), draw);
    // The run's summary: kept for a resident run until resident_epoch() moves (its bytes cannot change before), made
    // afresh for an arena run. The per-draw half (summary_certifies) is a box-corner test, so a resident run drawn every
    // frame costs one scan, not one a draw (spec M27-D3: the per-draw scan cost the render thread 61 ms a frame, s114).
    const detail::RunSummary* summary = run_summary(frame, draw);
    if (!summary || !detail::summary_certifies(*summary, draw)) return false;
    for (int stage = 0; stage < 2; ++stage)
        if (regional[stage] &&
            !regional[stage]->blocks.region_opaque(regional[stage]->desc, draw.textures[stage].sampler,
                                                   summary->boxes[stage]))
            return false;
    return true;
}

const detail::RunSummary* KeyDeriver::run_summary(const FrameList& frame, const DrawCall& draw) const {
    if (!draw.vertices.resident) {
        if (!detail::summarize_stage_run(frame.arena(), draw, arena_summary_)) return nullptr;
        return &arena_summary_;
    }
    const uint64_t epoch = resident_epoch();
    if (epoch != summary_epoch_ || summaries_.size() > kMaxRunSummaries) {
        summaries_.clear();
        summary_epoch_ = epoch;
    }
    const RunKey key = run_key(draw);
    const auto found = summaries_.find(key);
    if (found != summaries_.end()) return found->second.valid ? &found->second.summary : nullptr;
    CachedSummary& entry = summaries_[key];
    entry.valid = detail::summarize_stage_run(frame.arena(), draw, entry.summary);
    return entry.valid ? &entry.summary : nullptr;
}

KeyDeriver::RunKey KeyDeriver::run_key(const DrawCall& draw) {
    // The run and every layout field the summary reads: its position, diffuse and UV attributes' types and offsets.
    RunKey key;
    key.bytes = draw.vertices.resident;
    key.size = draw.vertices.size;
    key.stride = draw.layout.stride;
    key.count = draw.layout.count;
    for (uint8_t i = 0; i < draw.layout.count && i < 8; ++i) {
        const VertexAttribute& attribute = draw.layout.attributes[i];
        key.attributes[i] = uint32_t(attribute.slot) | uint32_t(attribute.type) << 8 | uint32_t(attribute.offset) << 16;
    }
    return key;
}

VertexProgramKey KeyDeriver::vertex_key(const DrawCall& draw, bool compat) const {
    VertexProgramKey key;
    key.points = draw.prim == Prim::PointList;
    if (draw.program.vertex == VertexMode::Nv2a) {
        key.family = Family::Nv2aVertex;
        // A draw without vertex data cannot occur in a valid frame; it gets an empty program no bank holds.
        if (draw.vertex_data) {
            key.xvs = draw.vertex_data->shader().microcode();
            key.lowering = draw.vertex_data->lowering().arithmetic == xshader::VertexArithmetic::Bounded ?
                bounded_lowering(compat) : Lowering::Strict;
        }
        // M17-D1 "vertex arithmetic": compat draws with the twin compiled as GLES2 compiles its NV2A pairs.
        key.gles2_arithmetic = compat;
    } else {
        key.family = Family::FixedVertex;
        key.fixed = make_fixed_vertex_key(draw, compat);
    }
    return key;
}

FragmentProgramKey KeyDeriver::fragment_key(const FrameList& frame, const DrawCall& draw, bool compat,
                                             uint8_t unit_w) const {
    FragmentProgramKey key;
    uint8_t sampled = 0;     // stages whose texture the source reads
    uint8_t projected = 0;   // of those, the stages that divide by w (combiner PROJECT2D)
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
    } else {
        key.family = Family::Stage;
        key.stage = gles2::make_stage_key(draw.program);
        key.certified_alpha = alpha_certified(frame, draw, compat) ? CompareFunc::Always : draw.program.alpha_test;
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

void KeyDeriver::resolve_deferred(const FrameList& frame, const DrawCall& draw) {
    // A deferred FVL draw (VertexDrawData::create_deferred) is decided here, from the bytes it draws, exactly as the
    // GLES2 backend decides it before choosing its pair (gles2/programs.cpp): the arena range holds exactly the draw's
    // vertices. Undecided, lowering() is the strict one, so without this every deferred draw would key strict. A draw
    // already decided (the gxm renderer decides while copying the run, VertexBoundsScan::copy_bounded) is left alone.
    if (draw.program.vertex == VertexMode::Nv2a && draw.vertex_data && draw.layout.stride && frame.holds(draw.vertices))
        draw.vertex_data->resolve_lowering(frame.bytes(draw.vertices), draw.vertices.size / draw.layout.stride,
                                           draw.layout);
}

DrawKeys KeyDeriver::derive(const FrameList& frame, const DrawCall& draw, bool compat) const {
    resolve_deferred(frame, draw);
    DrawKeys keys;
    keys.vertex = vertex_key(draw, compat);
    if (keys.vertex.family == Family::Nv2aVertex && keys.vertex.lowering != Lowering::Strict) {
        keys.strict_fallback = keys.vertex;
        keys.strict_fallback->lowering = Lowering::Strict;
    }
    // Only an NV2A program's w is known. A fixed-function vertex program may emit any w (a texture matrix gives w = 0),
    // so its divide stays (M17-D8).
    uint8_t unit_w = 0;
    if (draw.program.combiners && draw.program.vertex == VertexMode::Nv2a && draw.vertex_data)
        unit_w = gles2::unwritten_texture_w(draw.vertex_data->shader().program());
    keys.fragment = fragment_key(frame, draw, compat, unit_w);
    return keys;
}

KeyDeriver::ProgramMemo& KeyDeriver::program_memo(const std::shared_ptr<const VertexProgramSnapshot>& snapshot) {
    ++program_clock_;
    const VertexProgramSnapshot* address = snapshot.get();
    size_t index = last_program_;
    if (program_addresses_[index] != address) {
        index = kProgramMemoEntries;
        for (size_t i = 0; i < kProgramMemoEntries; ++i)
            if (program_addresses_[i] == address) {
                index = i;
                break;
            }
        if (index == kProgramMemoEntries) {
            // A program not seen lately takes the least recently used entry (an empty one has last_use 0). Releasing
            // the old snapshot there is what lets its address be reused, and only after it has left the memo.
            index = 0;
            for (size_t i = 1; i < kProgramMemoEntries; ++i)
                if (programs_[i].last_use < programs_[index].last_use) index = i;
            programs_[index] = ProgramMemo{snapshot};
            program_addresses_[index] = address;
        }
        last_program_ = index;
    }
    programs_[index].last_use = program_clock_;
    return programs_[index];
}

void KeyDeriver::release_unused_programs() {
    // use_count() == 1: the memo's reference is the only one, and no other thread can make another from it.
    for (size_t i = 0; i < kProgramMemoEntries; ++i)
        if (programs_[i].snapshot && programs_[i].snapshot.use_count() == 1) {
            programs_[i] = ProgramMemo{};
            program_addresses_[i] = nullptr;
        }
}

KeyId KeyDeriver::nv2a_key_id(ProgramMemo& memo, Lowering lowering, bool points, bool compat) {
    KeyId& id = memo.keys[size_t(lowering)][points ? 1 : 0][compat ? 1 : 0];
    if (id == 0) {
        VertexProgramKey key;
        key.family = Family::Nv2aVertex;
        key.xvs = memo.snapshot->microcode();
        key.lowering = lowering;
        key.points = points;
        key.gles2_arithmetic = compat;
        id = table_.intern(key);
    }
    return id;
}

DrawKeyIds KeyDeriver::derive_ids(const FrameList& frame, const DrawCall& draw, bool compat) {
    resolve_deferred(frame, draw);
    DrawKeyIds ids;
    uint8_t unit_w = 0;
    if (draw.program.vertex == VertexMode::Nv2a && draw.vertex_data) {
        // vertex_key()'s NV2A key and derive()'s strict fallback, by the snapshot instead of from its words.
        ProgramMemo& memo = program_memo(draw.vertex_data->shader_snapshot());
        const bool points = draw.prim == Prim::PointList;
        const bool bounded = draw.vertex_data->lowering().arithmetic == xshader::VertexArithmetic::Bounded;
        ids.vertex = nv2a_key_id(memo, bounded ? bounded_lowering(compat) : Lowering::Strict, points, compat);
        if (bounded) ids.strict_fallback = nv2a_key_id(memo, Lowering::Strict, points, compat);
        if (draw.program.combiners) {
            if (memo.unit_w < 0) memo.unit_w = gles2::unwritten_texture_w(memo.snapshot->program());
            unit_w = uint8_t(memo.unit_w);
        }
    } else {
        // A fixed-function or pre-transformed key is a few bytes made from the draw; an NV2A draw without vertex data
        // (which validation refuses) keys the empty program as derive() does.
        ids.vertex = table_.intern(vertex_key(draw, compat));
    }
    ids.fragment = table_.intern(fragment_key(frame, draw, compat, unit_w));
    return ids;
}

}  // namespace rhi::gxm::m17
