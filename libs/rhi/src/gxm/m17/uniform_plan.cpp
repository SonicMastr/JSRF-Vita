#include "gxm/m17/uniform_plan.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>

#include "gles2/combiner_source.h"

namespace rhi::gxm::m17 {
namespace {

constexpr size_t kBlockAlignment = 64;        // every run and block starts on a cache line (spec M17-D5)
constexpr size_t kRelativeConstantBytes = 192 * 16;   // c[0..191]: a relative-addressed program binds the whole file
constexpr size_t kRegisterBytes = 16;
// The padded block of a bounded relative-addressed program (xshader glsl_vertex.cpp padded_constants): one zero
// register before c[0] and one after c[191], which every relative read outside c[-96..95] lands on.
constexpr size_t kPaddingRowBytes = kRegisterBytes;

constexpr size_t round_up(size_t bytes, size_t unit) { return (bytes + unit - 1) / unit * unit; }

// ---- the words of a CombinerKey (gles2/combiner_source.cpp keeps the same constants privately) ----
// Four words per general stage (rgb inputs, rgb outputs, alpha inputs, alpha outputs), then the final words.
constexpr size_t kFinalAbcd = 32, kFinalEfg = 33, kStageCount = 34, kFlags = 35;
constexpr size_t kTextureModes = 36, kTextures = 40, kAlpha = 41;
constexpr uint32_t kMaxStages = 8;
constexpr uint32_t kModeBumpEnvMap = 6;

// Which registers a combiner reads (read_register in combiner_source.cpp). Register 1 is the stage constant c0, 2 is c1,
// 3 the fog colour; the final combiner's c0 and c1 are separate uniforms (stage 8).
struct CombinerReads {
    uint8_t stage_c0 = 0, stage_c1 = 0;   // bit n: the uniform named for stage n
    bool final_c0 = false, final_c1 = false, fog = false;

    // One input byte of a stage, or of the final combiner when `final_stage` is set. Bits 0-3 name the register.
    void note(uint32_t byte, uint32_t stage, bool final_stage, uint32_t flags) {
        const uint32_t reg = byte & 15;
        if (reg == 1) {
            if (final_stage) final_c0 = true;
            else stage_c0 = uint8_t(stage_c0 | (1u << ((flags & kCombinerUniqueC0) ? stage : 0)));
        } else if (reg == 2) {
            if (final_stage) final_c1 = true;
            else stage_c1 = uint8_t(stage_c1 | (1u << ((flags & kCombinerUniqueC1) ? stage : 0)));
        } else if (reg == 3) {
            fog = true;
        }
    }
    void note_four(uint32_t word, uint32_t stage, bool final_stage, uint32_t flags) {
        for (int shift = 24; shift >= 0; shift -= 8) note((word >> shift) & 255, stage, final_stage, flags);
    }
};

CombinerReads combiner_reads(const gles2::CombinerKey& key) {
    CombinerReads reads;
    const uint32_t flags = key.words[kFlags];
    const uint32_t stages = std::min(key.words[kStageCount], kMaxStages);
    // Every general stage emits all eight inputs (stage_source), whatever its output flags do with them.
    for (uint32_t stage = 0; stage < stages; ++stage) {
        reads.note_four(key.words[stage * 4], stage, false, flags);
        reads.note_four(key.words[stage * 4 + 2], stage, false, flags);
    }
    // final_source: both words zero is the plain "final = r0" path, which reads no register; otherwise e, f, a-d and g.
    const uint32_t abcd = key.words[kFinalAbcd], efg = key.words[kFinalEfg];
    if (abcd != 0 || efg != 0) {
        reads.note((efg >> 24) & 255, kMaxStages, true, flags);
        reads.note((efg >> 16) & 255, kMaxStages, true, flags);
        reads.note((efg >> 8) & 255, kMaxStages, true, flags);
        reads.note_four(abcd, kMaxStages, true, flags);
    }
    return reads;
}

// The stages the program samples, from the same rule the direct-read bits use (set_direct_reads keeps the bits of the
// stages the source samples and no others), so this cannot drift from the emitters.
uint8_t sampled_stages(const FragmentProgramKey& key) {
    if (key.family == Family::Combiner) {
        gles2::CombinerKey copy = key.combiner;
        gles2::set_direct_reads(copy, 0xFF, 0xFF);
        return copy.lod_free;
    }
    gles2::StageProgramKey copy = key.stage;
    gles2::set_direct_reads(copy, 0xFF);
    return copy.lod_free;
}

uint32_t key_alpha_compare(const FragmentProgramKey& key) {
    return key.family == Family::Combiner ? key.combiner.words[kAlpha] : key.stage.values[12];
}

// ---- the alpha test's thresholds ----

// The byte the alpha test compares: floor(f32(f32(alpha * 255) + 0.5)). Each step rounds to float, as the GLSL writes
// it; a fused multiply-add gives the same byte for every float in [0, 1] (the cycle-tuning analysis checked all of them).
int alpha_byte(float alpha) {
    const float scaled = alpha * 255.0f;
    const float shifted = scaled + 0.5f;
    return int(std::floor(shifted));
}

float float_from_bits(uint32_t bits) {
    float value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}

// t[k] for k = 0..256: t[0] = -1, t[256] = 2, t[k] the smallest float in [0, 1] whose byte is >= k. alpha_byte rises with
// alpha (each rounding is monotone), so a bisection over the bit patterns of the non-negative floats finds it.
const std::array<float, 257>& threshold_table() {
    static const std::array<float, 257> table = [] {
        std::array<float, 257> t{};
        t[0] = -1.0f;
        t[256] = 2.0f;
        constexpr uint32_t kOneBits = 0x3F800000u;   // 1.0f; alpha_byte(1.0f) == 255
        for (int k = 1; k < 256; ++k) {
            uint32_t low = 0, high = kOneBits;
            while (low < high) {
                const uint32_t middle = low + (high - low) / 2;
                if (alpha_byte(float_from_bits(middle)) >= k) high = middle;
                else low = middle + 1;
            }
            t[size_t(k)] = float_from_bits(low);
        }
        return t;
    }();
    return table;
}

void add_register(std::vector<FieldRef>& out, size_t& offset, FieldId id, uint8_t index) {
    out.push_back(FieldRef{id, index, uint16_t(offset), uint16_t(kRegisterBytes)});
    offset += kRegisterBytes;
}

// Fills `out` (cleared first, so a caller that keeps the vector allocates once).
void collect_layout(const FragmentProgramKey& key, std::vector<FieldRef>& out) {
    out.clear();
    size_t offset = 0;
    if (key.family == Family::Combiner) {
        const CombinerReads reads = combiner_reads(key.combiner);
        for (uint8_t n = 0; n < kMaxStages; ++n)
            if (reads.stage_c0 & (1u << n)) add_register(out, offset, FieldId::StageC0, n);
        for (uint8_t n = 0; n < kMaxStages; ++n)
            if (reads.stage_c1 & (1u << n)) add_register(out, offset, FieldId::StageC1, n);
        if (reads.final_c0) add_register(out, offset, FieldId::FinalC0, 0);
        if (reads.final_c1) add_register(out, offset, FieldId::FinalC1, 0);
        if (reads.fog) add_register(out, offset, FieldId::FogColor, 0);
        // textures_source: a BUMPENVMAP stage after stage 0 that samples reads bump_<stage>. Stage 0 keeps its
        // projected coordinates and reads none.
        for (uint8_t n = 1; n < 4; ++n)
            if (key.combiner.words[kTextureModes + n] == kModeBumpEnvMap &&
                (key.combiner.words[kTextures] & (1u << n)) != 0)
                add_register(out, offset, FieldId::Bump, n);
    }
    // The alpha threshold, a float or a float2 (gles2::native_cg_alpha_threshold_bytes), after the float4 registers: a
    // float2 starts on a 64-bit boundary, which every register end is.
    const uint16_t alpha_bytes = gles2::native_cg_alpha_threshold_bytes(CompareFunc(key_alpha_compare(key)));
    if (alpha_bytes != 0) {
        out.push_back(FieldRef{FieldId::AlphaThreshold, 0, uint16_t(offset), alpha_bytes});
        offset += alpha_bytes;
    }

    // The LOD bias lanes are a run of four floats at the end; the field of stage n is lane n (the GLSL's lod_bias.xyzw).
    const uint8_t sampled = sampled_stages(key);
    for (uint8_t n = 0; n < 4; ++n) {
        if ((sampled & (1u << n)) == 0 || key.reads[n].bias != BiasForm::ShaderBias) continue;
        out.push_back(FieldRef{FieldId::LodBias, n, uint16_t(offset + 4u * n), 4});
    }
}

// 32-bit word compare: Vita newlib's memcmp is a byte loop (spec M17-D6). `bytes` is a multiple of 4. The loads go
// through memcpy, which compiles to word loads and has no alignment requirement.
bool equal_words(const void* a, const void* b, size_t bytes) {
    const uint8_t* left = static_cast<const uint8_t*>(a);
    const uint8_t* right = static_cast<const uint8_t*>(b);
    for (size_t at = 0; at < bytes; at += 4) {
        uint32_t x, y;
        std::memcpy(&x, left + at, 4);
        std::memcpy(&y, right + at, 4);
        if (x != y) return false;
    }
    return true;
}

// The bytes a field takes from the draw; `compare` is the alpha compare the program emits. The destination is zeroed
// already.
void write_field(const DrawCall& draw, const FieldRef& field, CompareFunc compare, uint8_t* block) {
    uint8_t* at = block + field.offset;
    const float* source = nullptr;
    switch (field.id) {
        case FieldId::StageC0: source = draw.combiner.c0[field.index]; break;
        case FieldId::StageC1: source = draw.combiner.c1[field.index]; break;
        case FieldId::FinalC0: source = draw.combiner.final_c0; break;
        case FieldId::FinalC1: source = draw.combiner.final_c1; break;
        case FieldId::FogColor: source = draw.combiner.fog_color; break;
        case FieldId::Bump: source = draw.combiner.bump[field.index]; break;
        case FieldId::AlphaThreshold: {
            // gles2::native_cg_alpha_test: keep where alpha >= low (or < low, or low <= alpha < high) means the byte
            // compare holds. With R the reference byte: byte > R is byte >= R + 1, byte <= R is byte < R + 1, and
            // Never keeps nothing (a threshold of 2).
            const int reference = alpha_reference_byte(draw.pixel_uniforms.alpha_ref);
            float low = 0.0f, high = 0.0f;
            switch (compare) {
                case CompareFunc::Never: low = alpha_byte_threshold(256); break;
                case CompareFunc::Less:
                case CompareFunc::GreaterEqual: low = alpha_byte_threshold(reference); break;
                case CompareFunc::LessEqual:
                case CompareFunc::Greater: low = alpha_byte_threshold(reference + 1); break;
                case CompareFunc::Equal:
                case CompareFunc::NotEqual:
                    low = alpha_byte_threshold(reference);
                    high = alpha_byte_threshold(reference + 1);
                    break;
                case CompareFunc::Always: break;   // no field
            }
            std::memcpy(at, &low, sizeof low);
            if (field.size == 8) std::memcpy(at + 4, &high, sizeof high);
            return;
        }
        case FieldId::LodBias:
            std::memcpy(at, &draw.textures[field.index].sampler.lod_bias, sizeof(float));
            return;
    }
    std::memcpy(at, source, 4 * sizeof(float));
}

}  // namespace

// ---- the alpha test ----

float alpha_byte_threshold(int k) { return threshold_table()[size_t(std::clamp(k, 0, 256))]; }

int alpha_reference_byte(float alpha_ref) {
    const float scaled = alpha_ref * 255.0f;
    const float shifted = scaled + 0.5f;
    // Outside [0, 1] (never: xd3d8 writes byte / 255) the byte is still one the thresholds handle: below 0 every byte
    // is greater, above 255 every byte is smaller. A NaN (never written either) is taken as -1.
    if (!(shifted >= -1.0f)) return -1;
    if (!(shifted < 257.0f)) return 256;
    return int(std::floor(shifted));
}

// ---- the fragment layout ----

std::vector<FieldRef> fragment_layout(const FragmentProgramKey& key) {
    std::vector<FieldRef> layout;
    collect_layout(key, layout);
    return layout;
}

size_t fragment_layout_bytes(const std::vector<FieldRef>& layout) {
    size_t end = 0;
    for (const FieldRef& field : layout) end = std::max(end, size_t(field.offset) + field.size);
    return round_up(end, kRegisterBytes);
}

std::string field_name(const FieldRef& field) {
    const std::string index = std::to_string(unsigned(field.index));
    switch (field.id) {
        case FieldId::StageC0: return "stage_c0_" + index;
        case FieldId::StageC1: return "stage_c1_" + index;
        case FieldId::FinalC0: return "final_c0";
        case FieldId::FinalC1: return "final_c1";
        case FieldId::FogColor: return "fog_color";
        case FieldId::Bump: return "bump_" + index;
        case FieldId::AlphaThreshold: return "alpha_threshold";
        case FieldId::LodBias: return "lod_bias_" + index;
    }
    return {};
}

// ---- default values ----

DefaultValues DefaultValues::from_floats(const float* values, size_t count) {
    DefaultValues out;
    out.count = uint32_t(std::min(count, kMaxWords));
    if (out.count != 0) std::memcpy(out.bits.data(), values, out.count * sizeof(uint32_t));
    return out;
}

bool operator==(const DefaultValues& a, const DefaultValues& b) {
    if (a.count != b.count) return false;
    for (uint32_t i = 0; i < a.count; ++i)
        if (a.bits[i] != b.bits[i]) return false;
    return true;
}

// ---- the planner ----

void copy_block(const Block& block, uint8_t* destination) {
    std::memset(destination, 0, block.zero_before);
    std::memcpy(destination + block.zero_before, block.data, block.data_bytes);
    std::memset(destination + block.zero_before + block.data_bytes, 0, block.zero_after);
}

Block UniformPlanner::nv2a_constants(const VertexDrawData& data, bool bounded_program) {
    const auto& lowering = data.lowering();
    const bool padded = lowering.relative_constants && bounded_program;
    const size_t padding = padded ? 2 * kPaddingRowBytes : 0;
    const size_t payload = lowering.relative_constants ? kRelativeConstantBytes : 16 * lowering.constants.size();
    const size_t bytes = lowering.relative_constants ? round_up(kRelativeConstantBytes + padding, kBlockAlignment)
                                                     : round_up(payload, kBlockAlignment);
    if (bytes == 0) return Block{};

    // Two integer compares and two pointer compares (spec M17-D6), never a byte compare of the 3 KB: the snapshot and
    // the lowering name the program (and so which registers the block holds); the generation says the registers are
    // unchanged; the layout must be the one the bound program reads (a bounded key's strict fallback reads no zero row).
    // Generation 0 is "unknown".
    const void* shader = &data.shader();
    const void* chosen = &lowering;
    const uint64_t generation = data.constant_generation();
    const bool reuse = nv2a_last_.valid && generation != 0 && generation == nv2a_last_.generation &&
                       shader == nv2a_last_.shader && chosen == nv2a_last_.lowering && padded == nv2a_last_.padded;
    nv2a_last_ = Nv2aLast{true, shader, chosen, padded, generation};

    (reuse ? stats_.nv2a.reused : stats_.nv2a.written) += 1;
    (reuse ? stats_.nv2a.reused_bytes : stats_.nv2a.written_bytes) += bytes;

    static_assert(sizeof(std::array<float, 4>) == 16, "constants() is a run of float4 registers");
    Block block;
    block.reuse = reuse;
    block.bytes = bytes;
    block.data = reinterpret_cast<const uint8_t*>(data.constants().data());
    block.data_bytes = std::min(payload, 16 * data.constants().size());
    if (padded) {
        block.zero_before = kPaddingRowBytes;
        block.zero_after = kPaddingRowBytes;
    }
    return block;
}

Block UniformPlanner::fragment_block(const FragmentProgramKey& key, const DrawCall& draw) {
    collect_layout(key, fragment_scratch_fields_);
    const size_t payload = fragment_layout_bytes(fragment_scratch_fields_);
    if (payload == 0) return Block{};

    fragment_scratch_.assign(payload, 0);
    const CompareFunc compare = CompareFunc(key_alpha_compare(key));
    for (const FieldRef& field : fragment_scratch_fields_) write_field(draw, field, compare, fragment_scratch_.data());

    // The previous block of the same layout, from the host copy (never the uncached slot).
    const bool reuse = fragment_valid_ && fragment_fields_ == fragment_scratch_fields_ &&
                       fragment_last_.size() == payload &&
                       equal_words(fragment_last_.data(), fragment_scratch_.data(), payload);
    if (!reuse) {
        fragment_last_.swap(fragment_scratch_);
        fragment_fields_.swap(fragment_scratch_fields_);
        fragment_valid_ = true;
    }

    const size_t bytes = round_up(payload, kBlockAlignment);
    (reuse ? stats_.fragment.reused : stats_.fragment.written) += 1;
    (reuse ? stats_.fragment.reused_bytes : stats_.fragment.written_bytes) += bytes;

    Block block;
    block.reuse = reuse;
    block.bytes = bytes;
    block.data = fragment_last_.data();
    block.data_bytes = payload;
    return block;
}

Block UniformPlanner::fixed_block(const VertexUniforms& uniforms) {
    static_assert(sizeof(VertexUniforms) % 4 == 0, "VertexUniforms is compared in 32-bit words");
    static_assert(offsetof(VertexUniforms, world_view_proj) == 0, "world_view_proj is the block's first 16 floats");
    // The block the program reads: the struct, with world_view_proj's z column doubled (fixed_vertex_cg.h). x2 is
    // exact for every float but one whose double overflows (|x| >= 2^127), far beyond any projection.
    VertexUniforms doubled = uniforms;
    for (int row = 0; row < 4; ++row) doubled.world_view_proj[4 * row + 2] *= 2.0f;
    std::memcpy(fixed_scratch_.data(), &doubled, sizeof doubled);
    const bool reuse = fixed_valid_ && equal_words(fixed_last_.data(), fixed_scratch_.data(), sizeof doubled);
    if (!reuse) {
        fixed_last_ = fixed_scratch_;
        fixed_valid_ = true;
    }

    const size_t bytes = round_up(sizeof(VertexUniforms), kBlockAlignment);   // 352 -> 384
    (reuse ? stats_.fixed.reused : stats_.fixed.written) += 1;
    (reuse ? stats_.fixed.reused_bytes : stats_.fixed.written_bytes) += bytes;

    Block block;
    block.reuse = reuse;
    block.bytes = bytes;
    block.data = reinterpret_cast<const uint8_t*>(fixed_last_.data());
    block.data_bytes = sizeof(VertexUniforms);
    return block;
}

bool UniformPlanner::default_needs_reserve(ProgramId program, const DefaultValues& values, bool scene_began,
                                           DefaultStage stage) {
    DefaultState& state = defaults_[size_t(stage)];
    if (values.count == 0) {
        // No default uniforms. Nothing to reserve, but libgxm dropped any earlier reservation when this program was
        // set, so the earlier program must reserve again if it comes back.
        state.reserved = false;
        state.program = program;
        return false;
    }
    const bool needed = scene_began || !state.reserved || state.program != program || !(state.values == values);
    if (needed) {
        state.reserved = true;
        state.program = program;
        state.values = values;
        ++stats_.default_reserved;
    } else {
        ++stats_.default_skipped;
    }
    return needed;
}

void UniformPlanner::restart_reuse() {
    nv2a_last_ = Nv2aLast{};
    fragment_valid_ = false;
    fixed_valid_ = false;
}

}  // namespace rhi::gxm::m17
