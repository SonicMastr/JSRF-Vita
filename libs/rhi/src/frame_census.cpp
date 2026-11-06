#include <rhi/frame_census.h>
#include <rhi/vertex_payload.h>
#include <rhi/native_vertices.h>
#include <rhi/vertex_reuse.h>
#include "gxm/combiner_bank.h"
#include "gxm/diagnostic_support.h"
#include "gxm/fixed_vertices.h"
#include "gxm/m17/frame_walk.h"
#include "gxm/m17/geometry_plan.h"
#include "gxm/m17/program_keys.h"
#include "gxm/m17/state_shadow.h"
#include "gxm/m17/texture_layout.h"
#include "gxm/m17/uniform_plan.h"
#include "gxm/vertex_keys.h"
#include "texture_table.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <cstring>
#include <cstdio>
#include <map>
#include <ostream>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace rhi {
namespace {
struct Material {
    ProgramKey program;
    GxmCombinerKey combiner{};
    bool operator==(const Material& other) const {
        return program == other.program && combiner == other.combiner;
    }
};
struct Combination {
    size_t layout, material, pipeline, shader;
    VertexMode mode;
    Prim primitive;
    std::array<unsigned,5> vertex_flags;
    uint64_t draws = 0;
    bool operator==(const Combination& other) const {
        return layout == other.layout && material == other.material && pipeline == other.pipeline &&
               shader == other.shader && mode == other.mode && primitive == other.primitive &&
               vertex_flags == other.vertex_flags;
    }
};
struct VertexPair {
    // Exact shader ID substitutes for a live bank pointer. SIZE_MAX is the
    // single immutable fixed-function source; numeric CPU fallbacks add no pair.
    size_t source = SIZE_MAX;
    gxm::VertexBindingPlan bindings;
    gxm::VertexFragment fragment = gxm::VertexFragment::Color;
    gxm::BlendKey blend;
    bool specialized = false;
    GxmCombinerKey combiner{};
    bool operator==(const VertexPair& other) const {
        return source==other.source && bindings==other.bindings && fragment==other.fragment &&
            blend==other.blend && specialized==other.specialized && combiner==other.combiner;
    }
};
template<class T> size_t remember(std::vector<T>& entries, const T& value, size_t limit, std::string& err) {
    const auto found = std::find(entries.begin(), entries.end(), value);
    if (found != entries.end()) return size_t(found - entries.begin());
    if (entries.size() == limit) {
        err = "RHI census metadata limit exhausted; report is incomplete";
        return SIZE_MAX;
    }
    entries.push_back(value);
    return entries.size() - 1;
}
struct PairModel {
    std::vector<VertexPair> pairs;
    std::vector<std::vector<size_t>> recent_frames;
    FrameCensusPairStats counts;
    bool add(const VertexPair& key, std::vector<size_t>& frame_pairs, size_t limit, std::string& err) {
        const auto id=remember(pairs,key,limit,err);
        if (id==SIZE_MAX) return false;
        remember(frame_pairs,id,limit,err);
        return err.empty();
    }
    void finish(std::vector<size_t> frame_pairs) {
        counts.unique_pairs=pairs.size();
        counts.peak_frame_pairs=std::max(counts.peak_frame_pairs,frame_pairs.size());
        if (recent_frames.size()==3) recent_frames.erase(recent_frames.begin());
        recent_frames.push_back(std::move(frame_pairs));
        // M16 census contract: a hypothetical three-submission working set,
        // not observed GPU completion and not permission to evict live handles.
        std::vector<bool> seen(pairs.size());
        size_t total=0;
        for (const auto& frame:recent_frames) for (const auto id:frame) if (!seen[id]) {
            seen[id]=true; ++total;
        }
        counts.peak_three_frame_pairs=std::max(counts.peak_three_frame_pairs,total);
    }
};
void json_string(std::ostream& out, const std::string& value) {
    out << '"';
    constexpr char digits[] = "0123456789abcdef";
    for (const unsigned char c : value) {
        if (c == '"' || c == '\\') out << '\\' << char(c);
        else if (c < 32) out << "\\u00" << digits[c >> 4] << digits[c & 15];
        else out << char(c);
    }
    out << '"';
}
template<class T> void json_numbers(std::ostream& out, const T& values) {
    out << '[';
    bool first = true;
    for (auto value : values) {
        if (!first) out << ',';
        first = false;
        out << uint64_t(value);
    }
    out << ']';
}
void json_pair_counts(std::ostream& out, const FrameCensusPairStats& counts) {
    out << "{\"unique_pairs\":" << counts.unique_pairs
        << ",\"peak_frame_pairs\":" << counts.peak_frame_pairs
        << ",\"peak_three_frame_pairs\":" << counts.peak_three_frame_pairs << '}';
}

// ---- M17 S9: slot bytes, target sizes and the state-change mix ----
constexpr uint64_t kSlotAlignment = 64;       // every run and block starts on a cache line (spec M17-D5)
constexpr uint64_t kSlotGuardBytes = 16;      // each slot ends in a 16-byte overfetch guard (spec M17-D5)
constexpr uint64_t kRelativeConstantBytes = 3072;   // c[0..191] x 16 bytes: a relative-addressed program binds the file
// A bounded relative-addressed program's block also has a zero row before and after the file (gxm UniformPlanner):
// 3,104 bytes, reserved as 3,136.
constexpr uint64_t kPaddedRelativeConstantBytes = 3136;
constexpr uint64_t kFixedVertexUniformBytes = 384;  // VertexUniforms is 352 bytes, rounded to 64
constexpr uint64_t kCombinerFragmentBytes = 576;    // CombinerUniforms is 528 bytes, rounded to 64
constexpr uint64_t kPlainFragmentBytes = 64;        // PixelUniforms is 16 bytes, rounded to 64 (an upper bound)

uint64_t round_up_64(uint64_t bytes) { return (bytes + kSlotAlignment - 1) / kSlotAlignment * kSlotAlignment; }

using TargetSize = std::pair<uint32_t, uint32_t>;
constexpr TargetSize kBackBufferSize{640, 480};

// The vertex uniform block a draw would write: none (pre-transformed, or an NV2A program with no constants), the fixed
// program's VertexUniforms, or the NV2A program's bound constants.
enum class VertexBlock : uint8_t { None, Fixed, Nv2a };
// The identity of everything a draw changes besides geometry, enough to compare with its predecessor.
struct DrawState {
    // Program: the vertex program is chosen by the mode, layout and (NV2A) microcode and lowering, the fragment
    // program by the material; blend is patched into it but counted on its own.
    size_t layout = 0, material = 0, shader = SIZE_MAX;
    VertexMode mode = VertexMode::PreTransformed;
    std::array<unsigned, 5> vertex_flags{};
    bool bounded = false;
    TextureBinding textures[4];
    gxm::BlendKey blend;
    bool depth_enable = false, depth_write = false;
    CompareFunc depth_func = CompareFunc::Always;
    VertexBlock vertex_block = VertexBlock::None;
    VertexUniforms fixed_uniforms{};
    uint64_t constant_generation = 0;     // NV2A: 0 proves nothing, so such a block never matches
    bool combiner_block = false;
    CombinerUniforms combiner{};
    PixelUniforms pixel{};
};
bool same_program(const DrawState& a, const DrawState& b) {
    return a.layout == b.layout && a.material == b.material && a.shader == b.shader && a.mode == b.mode &&
           a.vertex_flags == b.vertex_flags && a.bounded == b.bounded;
}
bool same_textures(const DrawState& a, const DrawState& b) {
    for (unsigned slot = 0; slot < 4; ++slot)
        if (a.textures[slot].texture != b.textures[slot].texture ||
            !(a.textures[slot].sampler == b.textures[slot].sampler)) return false;
    return true;
}
bool same_depth(const DrawState& a, const DrawState& b) {
    return a.depth_enable == b.depth_enable && a.depth_func == b.depth_func && a.depth_write == b.depth_write;
}
bool same_vertex_block(const DrawState& a, const DrawState& b) {
    if (a.vertex_block != b.vertex_block) return false;
    switch (a.vertex_block) {
        case VertexBlock::None: return true;
        case VertexBlock::Fixed:
            return std::memcmp(&a.fixed_uniforms, &b.fixed_uniforms, sizeof a.fixed_uniforms) == 0;
        case VertexBlock::Nv2a:
            return a.shader == b.shader && a.bounded == b.bounded && a.constant_generation != 0 &&
                   a.constant_generation == b.constant_generation;
    }
    return false;
}
bool same_fragment_block(const DrawState& a, const DrawState& b) {
    if (a.combiner_block != b.combiner_block) return false;
    if (a.combiner_block) return std::memcmp(&a.combiner, &b.combiner, sizeof a.combiner) == 0;
    return std::memcmp(&a.pixel, &b.pixel, sizeof a.pixel) == 0;
}

void add_mix(FrameCensusChangeMix& total, const FrameCensusChangeMix& add) {
    total.transitions += add.transitions; total.program_changes += add.program_changes;
    total.texture_changes += add.texture_changes; total.blend_changes += add.blend_changes;
    total.depth_changes += add.depth_changes; total.uniform_buffer_changes += add.uniform_buffer_changes;
    total.vertex_uniform_changes += add.vertex_uniform_changes;
    total.fragment_uniform_changes += add.fragment_uniform_changes;
}
void max_slot(FrameCensusSlotBytes& peak, const FrameCensusSlotBytes& frame) {
    peak.vertex_index_run_bytes = std::max(peak.vertex_index_run_bytes, frame.vertex_index_run_bytes);
    peak.nv2a_constant_bytes = std::max(peak.nv2a_constant_bytes, frame.nv2a_constant_bytes);
    peak.generated_line_index_bytes = std::max(peak.generated_line_index_bytes, frame.generated_line_index_bytes);
    peak.fixed_vertex_uniform_bytes = std::max(peak.fixed_vertex_uniform_bytes, frame.fixed_vertex_uniform_bytes);
    peak.fragment_uniform_bytes = std::max(peak.fragment_uniform_bytes, frame.fragment_uniform_bytes);
    peak.slot_bytes = std::max(peak.slot_bytes, frame.slot_bytes);
}
void sum_slot(FrameCensusSlotBytes& total, const FrameCensusSlotBytes& frame) {
    total.vertex_index_run_bytes += frame.vertex_index_run_bytes;
    total.nv2a_constant_bytes += frame.nv2a_constant_bytes;
    total.generated_line_index_bytes += frame.generated_line_index_bytes;
    total.fixed_vertex_uniform_bytes += frame.fixed_vertex_uniform_bytes;
    total.fragment_uniform_bytes += frame.fragment_uniform_bytes;
    total.slot_bytes += frame.slot_bytes;
}
void json_slot(std::ostream& out, const FrameCensusSlotBytes& slot) {
    out << "{\"vertex_index_run_bytes\":" << slot.vertex_index_run_bytes
        << ",\"nv2a_constant_bytes\":" << slot.nv2a_constant_bytes
        << ",\"generated_line_index_bytes\":" << slot.generated_line_index_bytes
        << ",\"fixed_vertex_uniform_bytes\":" << slot.fixed_vertex_uniform_bytes
        << ",\"fragment_uniform_bytes\":" << slot.fragment_uniform_bytes
        << ",\"slot_bytes\":" << slot.slot_bytes << '}';
}
void json_mix(std::ostream& out, const FrameCensusChangeMix& mix) {
    out << "{\"transitions\":" << mix.transitions << ",\"program_changes\":" << mix.program_changes
        << ",\"texture_changes\":" << mix.texture_changes << ",\"blend_changes\":" << mix.blend_changes
        << ",\"depth_changes\":" << mix.depth_changes << ",\"uniform_buffer_changes\":" << mix.uniform_buffer_changes
        << ",\"vertex_uniform_changes\":" << mix.vertex_uniform_changes
        << ",\"fragment_uniform_changes\":" << mix.fragment_uniform_changes << '}';
}

// ---- M17 Task 23: the full model, built on the real portable M17 code ----
// A revision of a texture, or a destroyed texture, that the GPU may still read stays in the arena until the frame that
// last read it has retired: a slot is reused three frames later (M16-D8, M17-D5), so frame N releases epoch N-3.
constexpr uint64_t kRetireLagFrames = 3;

void add_reuse_kind(FrameCensusReuseKind& total, const FrameCensusReuseKind& add) {
    total.blocks += add.blocks; total.hits += add.hits; total.bytes += add.bytes; total.hit_bytes += add.hit_bytes;
}
void add_reuse(FrameCensusUniformReuse& total, const FrameCensusUniformReuse& add) {
    add_reuse_kind(total.nv2a, add.nv2a); add_reuse_kind(total.fragment, add.fragment);
    add_reuse_kind(total.fixed, add.fixed);
}
FrameCensusReuseKind reuse_since(const gxm::m17::KindStats& before, const gxm::m17::KindStats& after) {
    FrameCensusReuseKind kind;
    kind.hits = after.reused - before.reused;
    kind.blocks = kind.hits + (after.written - before.written);
    kind.hit_bytes = after.reused_bytes - before.reused_bytes;
    kind.bytes = kind.hit_bytes + (after.written_bytes - before.written_bytes);
    return kind;
}
uint64_t reused_bytes(const FrameCensusUniformReuse& reuse) {
    return reuse.nv2a.hit_bytes + reuse.fragment.hit_bytes + reuse.fixed.hit_bytes;
}

// The swizzled texture arena of spec M17-D7, driven by the frame's commands in order. Only Sampled textures live in it
// (targets are CDRAM surfaces, counted by TargetTracker). Allocations are rounded to the arena's 64-byte granule; the
// model does not place them, so fragmentation is the headroom the caller adds.
class TextureArenaModel {
public:
    void begin_frame(uint64_t serial) {
        serial_ = serial;
        auto released = std::remove_if(retiring_.begin(), retiring_.end(),
            [&](const Retiring& entry) { return entry.release_at <= serial_; });
        for (auto at = released; at != retiring_.end(); ++at) retiring_bytes_ -= at->bytes;
        retiring_.erase(released, retiring_.end());
    }
    void create(const TextureCreate& create, FrameCensusTextureArena& stats) {
        if (create.desc.usage != TextureUsage::Sampled) return;
        ++stats.sampled_creates;
        if (!is_power_of_two(create.desc.width) || !is_power_of_two(create.desc.height))
            ++stats.non_power_of_two_creates;
        const uint64_t bytes = round_up_64(gxm::m17::swizzled_texture_bytes(create.desc));
        live_[create.id] = Texture{bytes, 0};
        live_bytes_ += bytes;
        note_peaks(stats);
    }
    // A draw that reads the texture: its current revision is in flight until this frame retires.
    void read(TextureId id) {
        const auto found = live_.find(id);
        if (found != live_.end()) found->second.last_read = serial_;
    }
    void update(TextureId id, FrameCensusTextureArena& stats) {
        const auto found = live_.find(id);
        if (found == live_.end() || !in_flight(found->second)) return;   // an unread revision is written in place
        // M17-D7: the GPU may still sample the old texels, so the update goes to a new revision. The new one is
        // unread, so further updates in the same burst are in place.
        retiring_.push_back({found->second.last_read + kRetireLagFrames, found->second.bytes});
        retiring_bytes_ += found->second.bytes;
        found->second.last_read = 0;
        ++stats.cow_revisions;
        note_peaks(stats);
    }
    void destroy(TextureId id, FrameCensusTextureArena& stats) {
        const auto found = live_.find(id);
        if (found == live_.end()) return;
        live_bytes_ -= found->second.bytes;
        if (in_flight(found->second)) {
            retiring_.push_back({found->second.last_read + kRetireLagFrames, found->second.bytes});
            retiring_bytes_ += found->second.bytes;
        }
        live_.erase(found);
        note_peaks(stats);
    }
private:
    struct Texture { uint64_t bytes = 0; uint64_t last_read = 0; };   // last_read: frame serial, 0 = never read
    struct Retiring { uint64_t release_at; uint64_t bytes; };
    static bool is_power_of_two(uint32_t value) { return value != 0 && (value & (value - 1)) == 0; }
    bool in_flight(const Texture& texture) const {
        return texture.last_read != 0 && texture.last_read + kRetireLagFrames > serial_;
    }
    void note_peaks(FrameCensusTextureArena& stats) const {
        stats.peak_live_bytes = std::max(stats.peak_live_bytes, live_bytes_);
        stats.peak_bytes = std::max(stats.peak_bytes, live_bytes_ + retiring_bytes_);
        stats.peak_live_images = std::max<uint64_t>(stats.peak_live_images, live_.size());
        stats.peak_images = std::max<uint64_t>(stats.peak_images, live_.size() + retiring_.size());
    }
    uint64_t serial_ = 0;
    std::unordered_map<TextureId, Texture> live_;
    std::vector<Retiring> retiring_;
    uint64_t live_bytes_ = 0, retiring_bytes_ = 0;
};
// walk_frame's visitor for the texture arena: only texture commands and the textures a draw reads matter.
struct TextureArenaVisitor {
    TextureArenaModel& model;
    FrameCensusTextureArena& stats;
    void begin_frame(uint64_t) {}
    void begin_pass(const gxm::m17::PassBegin&) {}
    void clear(const ClearOp&) {}
    void end_pass() {}
    void present() {}
    void draw(const DrawCall& call) {
        for (int stage = 0; stage < 4; ++stage)
            if (program_reads_texture(call.program, stage)) model.read(call.textures[stage].texture);
    }
    void create_texture(const TextureCreate& create) { model.create(create, stats); }
    void update_texture(const TextureUpdate& update) { model.update(update.id, stats); }
    void destroy_texture(TextureId id) { model.destroy(id, stats); }
};

// The bank entries and patched objects a run would need (M17-D10), from the same KeyDeriver the renderer and the
// collector run. State that persists across frames lives here.
uint64_t pack_blend(const gxm::BlendKey& blend) {
    return uint64_t(blend.enabled) | uint64_t(blend.mask) << 1 | uint64_t(blend.op) << 5 |
           uint64_t(blend.src) << 8 | uint64_t(blend.dst) << 13 | uint64_t(blend.alpha_src) << 18 |
           uint64_t(blend.alpha_dst) << 23;
}
class PatchedModel {
public:
    // The keys of every draw of `frame`, in draw order (texture commands applied where they sit).
    void derive_frame(const FrameList& frame) {
        keys_.clear();
        compat_fragments_.clear();
        deriver_.walk(frame, [&](const DrawCall& draw) {
            keys_.push_back(deriver_.derive(frame, draw, false));
            compat_fragments_.push_back(deriver_.derive(frame, draw, true).fragment);
        });
    }
    const gxm::m17::DrawKeys& keys(size_t draw_index) const { return keys_[draw_index]; }
    void note_draw(size_t draw_index, size_t layout, const gxm::BlendKey& blend, FrameCensusPatchedFamilies& stats) {
        const auto& draw_keys = keys_[draw_index];
        const size_t vertex = vertex_id(draw_keys.vertex, stats);
        if (draw_keys.strict_fallback) vertex_id(*draw_keys.strict_fallback, stats);
        const size_t fragment = fragment_id(draw_keys.fragment, stats);
        const std::pair<size_t, size_t> vertex_pair{vertex, layout};
        const std::pair<size_t, uint64_t> fragment_pair{fragment, pack_blend(blend)};
        patched_vertex_.insert(vertex_pair); patched_fragment_.insert(fragment_pair);
        frame_vertex_.insert(vertex_pair); frame_fragment_.insert(fragment_pair);
        const auto& compat = compat_fragments_[draw_index];
        if (!fragment_ids_.count(compat)) compat_only_.insert(compat);
    }
    void finish_frame(FrameCensusPatchedFamilies& stats) {
        stats.patched_vertex = patched_vertex_.size(); stats.patched_fragment = patched_fragment_.size();
        stats.peak_frame_patched_vertex = std::max<uint64_t>(stats.peak_frame_patched_vertex, frame_vertex_.size());
        stats.peak_frame_patched_fragment = std::max<uint64_t>(stats.peak_frame_patched_fragment, frame_fragment_.size());
        frame_vertex_.clear(); frame_fragment_.clear();
        // A key first seen as a compat-only one may have turned up as a normal key since.
        for (auto at = compat_only_.begin(); at != compat_only_.end();)
            at = fragment_ids_.count(*at) ? compat_only_.erase(at) : std::next(at);
        stats.compat_added_fragment_keys = compat_only_.size();
    }
private:
    size_t vertex_id(const gxm::m17::VertexProgramKey& key, FrameCensusPatchedFamilies& stats) {
        const auto found = vertex_ids_.find(key);
        if (found != vertex_ids_.end()) return found->second;
        const size_t id = vertex_ids_.size();
        vertex_ids_.emplace(key, id);
        ++stats.vertex_keys;
        if (key.family == gxm::m17::Family::FixedVertex) ++stats.fixed_keys;
        else if (key.lowering != gxm::m17::Lowering::Strict) ++stats.nv2a_bounded_keys;   // bounded or native
        else ++stats.nv2a_strict_keys;
        return id;
    }
    size_t fragment_id(const gxm::m17::FragmentProgramKey& key, FrameCensusPatchedFamilies& stats) {
        const auto found = fragment_ids_.find(key);
        if (found != fragment_ids_.end()) return found->second;
        const size_t id = fragment_ids_.size();
        fragment_ids_.emplace(key, id);
        ++stats.fragment_keys;
        if (key.family == gxm::m17::Family::Combiner) ++stats.combiner_keys; else ++stats.stage_keys;
        return id;
    }
    gxm::m17::KeyDeriver deriver_;
    std::vector<gxm::m17::DrawKeys> keys_;
    std::vector<gxm::m17::FragmentProgramKey> compat_fragments_;
    std::unordered_map<gxm::m17::VertexProgramKey, size_t> vertex_ids_;
    std::unordered_map<gxm::m17::FragmentProgramKey, size_t> fragment_ids_;
    std::unordered_set<gxm::m17::FragmentProgramKey> compat_only_;
    std::set<std::pair<size_t, size_t>> patched_vertex_, frame_vertex_;
    std::set<std::pair<size_t, uint64_t>> patched_fragment_, frame_fragment_;
};

void json_shading(std::ostream& out, const FrameCensusShadingKinds& kinds) {
    static const char* const kNames[] = {"indexed_list", "indexed_strip", "plain_list", "plain_strip", "other"};
    out << '{';
    for (size_t k = 0; k < kinds.size(); ++k) {
        const FrameCensusShading& s = kinds[k];
        out << (k ? "," : "") << '"' << kNames[k] << "\":{\"draws\":" << s.draws << ",\"elements\":" << s.elements
            << ",\"triangles\":" << s.triangles << ",\"shaded\":" << s.shaded
            << ",\"shaded_reordered\":" << s.shaded_reordered << '}';
    }
    out << '}';
}

// One draw's shading (rhi/vertex_reuse.h): as it comes and reordered, and in `drawn` the vertices shaded as it comes
// (0 for a draw that is not triangles). False for indices outside the frame's arena.
bool add_shading(const FrameList& frame, const DrawCall& draw, FrameCensusShadingKinds& kinds, uint64_t& drawn) {
    drawn = 0;
    const bool indexed = draw.indices.size != 0;
    const bool list = draw.prim == Prim::TriangleList, strip = draw.prim == Prim::TriangleStrip;
    FrameCensusShadingKind kind = FrameCensusShadingKind::Other;
    if (list) kind = indexed ? FrameCensusShadingKind::IndexedList : FrameCensusShadingKind::PlainList;
    if (strip) kind = indexed ? FrameCensusShadingKind::IndexedStrip : FrameCensusShadingKind::PlainStrip;
    FrameCensusShading& s = kinds[size_t(kind)];
    ++s.draws;
    s.elements += draw.count;
    if (!list && !strip) return true;
    const uint64_t triangles = list ? draw.count / 3 : (draw.count >= 3 ? draw.count - 2 : 0);
    if (!indexed) {
        // Sequential indices never repeat: every vertex is shaded, in any order.
        s.triangles += triangles;
        s.shaded += draw.count;
        s.shaded_reordered += draw.count;
        drawn = draw.count;
        return true;
    }
    // The draw's indices from `first` on, within its index range (in the arena, or resident: FrameList::bytes).
    if ((uint64_t(draw.first) + draw.count) * 2 > draw.indices.size) return false;
    std::vector<uint16_t> indices(draw.count);
    std::memcpy(indices.data(), frame.bytes(draw.indices) + size_t(draw.first) * 2, size_t(draw.count) * 2);
    drawn = shaded_vertices(indices.data(), indices.size());
    s.shaded += drawn;
    std::vector<uint16_t> reordered = list ? indices : strip_to_list(indices.data(), indices.size());
    s.triangles += list ? triangles : reordered.size() / 3;
    optimize_for_reuse(reordered.data(), reordered.size());
    s.shaded_reordered += shaded_vertices(reordered.data(), reordered.size());
    return true;
}
// Spec M18-D4.16: the planes of the clip volume a clip-space position (x, y, z, w) lies outside, one bit each. A NaN
// lies outside none (every comparison is false), so it never makes a draw count as culled.
uint32_t outside_planes(const float clip[4]) {
    const float x = clip[0], y = clip[1], z = clip[2], w = clip[3];
    return uint32_t(x > w) | uint32_t(x < -w) << 1 | uint32_t(y > w) << 2 | uint32_t(y < -w) << 3 |
           uint32_t(z < 0.0f) << 4 | uint32_t(z > w) << 5;
}

// Whether every vertex of `draw`'s run lies outside one plane of the clip volume. `known` is false when the census
// cannot compute the positions. Every vertex of the run is checked, a superset of those the draw reads, so a draw
// counted outside draws no pixel (a triangle whose vertices all lie in one half-space lies in it whole, whatever the
// signs of w). Positions: a pre-transformed draw's own (clip space), a fixed-function draw's (x, y, z, 1) times
// WORLD x VIEW x PROJECTION (row vectors, D3D's order; fixed.vert.glsl), an NV2A draw's from the CPU path
// (lower_native_vertex_draw, which ends in the same clip space).
bool outside_clip_volume(const FrameList& frame, const DrawCall& draw, NativeVertexFallback& lowered, bool& known) {
    known = false;
    const FrameList* source = &frame;
    const DrawCall* positioned = &draw;
    if (draw.program.vertex == VertexMode::Nv2a) {
        std::string reason;
        if (!draw.vertex_data || !lower_native_vertex_draw(frame, draw, lowered, reason)) return false;
        source = &lowered.storage;
        positioned = &lowered.draw;
    }
    const VertexLayout& layout = positioned->layout;
    const VertexAttribute* position = nullptr;
    for (uint8_t a = 0; a < layout.count && a < 8; ++a)
        if (layout.attributes[a].slot == AttribSlot::Position) position = &layout.attributes[a];
    if (!position || (position->type != AttribType::Float3 && position->type != AttribType::Float4) || !layout.stride ||
        !source->holds(positioned->vertices))
        return false;
    const size_t components = position->type == AttribType::Float4 ? 4 : 3;
    if (size_t(position->offset) + components * 4 > layout.stride) return false;
    const size_t count = positioned->vertices.size / layout.stride;
    if (count == 0) return false;
    const uint8_t* run = source->bytes(positioned->vertices);
    const bool fixed = positioned->program.vertex == VertexMode::FixedFunction;
    const float* m = positioned->vertex_uniforms.world_view_proj;
    uint32_t outside = 0x3F;
    for (size_t v = 0; v < count && outside != 0; ++v) {
        float p[4] = {0, 0, 0, 1};
        std::memcpy(p, run + v * layout.stride + position->offset, components * 4);
        float clip[4];
        if (fixed) {
            for (int c = 0; c < 4; ++c) clip[c] = p[0] * m[c] + p[1] * m[4 + c] + p[2] * m[8 + c] + m[12 + c];
        } else {
            std::memcpy(clip, p, sizeof clip);
        }
        outside &= outside_planes(clip);
    }
    known = true;
    return outside != 0;
}

// The pass type of one draw as the GXM renderer issues it (FrameCensusPassTypes).
enum class PassType { Opaque, Masked, Blended, NoFragment };
PassType pass_type(const DrawCall& draw, const gxm::m17::FragmentProgramKey& fragment) {
    if (gxm::m17::fragment_work_unobservable(draw)) return PassType::NoFragment;
    if (fragment.certified_alpha != CompareFunc::Always) return PassType::Masked;
    const PipelineState& p = draw.pipeline;
    const bool reads_target = p.blend_enable && !(p.src == BlendFactor::One && p.dst == BlendFactor::Zero &&
                                                  p.blend_op == BlendOp::Add);
    return reads_target ? PassType::Blended : PassType::Opaque;
}

// Counts the frame's pass types and switches, pass by pass (`draw_pass` gives each draw's pass).
void count_pass_types(const std::vector<PassType>& types, const std::vector<uint32_t>& draw_pass,
                      FrameCensusPassTypes& out) {
    bool after_masked = false, pass_masked = false, pass_blended = false;
    for (size_t i = 0; i < types.size(); ++i) {
        if (i > 0 && draw_pass[i] != draw_pass[i - 1]) {
            out.sorted_flush_all += pass_masked && pass_blended;
            after_masked = pass_masked = pass_blended = false;
        }
        switch (types[i]) {
        case PassType::NoFragment: ++out.no_fragment; continue;   // neither starts nor ends a switch
        case PassType::Masked: ++out.masked; pass_masked = true; after_masked = true; continue;
        case PassType::Opaque: ++out.opaque; break;
        case PassType::Blended: ++out.blended; pass_blended = true; break;
        }
        if (after_masked) ++out.flush_all;
        after_masked = false;
    }
    out.sorted_flush_all += pass_masked && pass_blended;
}

void add_pass_types(FrameCensusPassTypes& into, const FrameCensusPassTypes& from) {
    into.opaque += from.opaque;
    into.masked += from.masked;
    into.blended += from.blended;
    into.no_fragment += from.no_fragment;
    into.flush_all += from.flush_all;
    into.sorted_flush_all += from.sorted_flush_all;
}

void json_pass_types(std::ostream& out, const FrameCensusPassTypes& t) {
    out << "{\"opaque\":" << t.opaque << ",\"masked\":" << t.masked << ",\"blended\":" << t.blended
        << ",\"no_fragment\":" << t.no_fragment << ",\"flush_all\":" << t.flush_all
        << ",\"sorted_flush_all\":" << t.sorted_flush_all << '}';
}

void add_culling(FrameCensusCulling& into, const FrameCensusCulling& from) {
    into.draws += from.draws;
    into.outside += from.outside;
    into.unknown += from.unknown;
    into.shaded += from.shaded;
    into.outside_shaded += from.outside_shaded;
}

void json_culling(std::ostream& out, const FrameCensusCulling& c) {
    out << "{\"draws\":" << c.draws << ",\"outside\":" << c.outside << ",\"unknown\":" << c.unknown
        << ",\"shaded\":" << c.shaded << ",\"outside_shaded\":" << c.outside_shaded << '}';
}

void add_vertex_families(FrameCensusVertexFamilies& into, const FrameCensusVertexFamilies& from) {
    for (auto [to, add] : {std::pair{&into.fixed, &from.fixed}, std::pair{&into.nv2a_strict, &from.nv2a_strict},
                           std::pair{&into.nv2a_bounded, &from.nv2a_bounded}}) {
        to->draws += add->draws;
        to->shaded += add->shaded;
    }
}

void json_vertex_families(std::ostream& out, const FrameCensusVertexFamilies& f) {
    const auto family = [&out](const char* name, const FrameCensusVertexFamily& v, bool last) {
        out << '"' << name << "\":{\"draws\":" << v.draws << ",\"shaded\":" << v.shaded << '}' << (last ? "" : ",");
    };
    out << '{';
    family("fixed", f.fixed, false);
    family("nv2a_strict", f.nv2a_strict, false);
    family("nv2a_bounded", f.nv2a_bounded, true);
    out << '}';
}

void add_shading_kinds(FrameCensusShadingKinds& into, const FrameCensusShadingKinds& from) {
    for (size_t k = 0; k < into.size(); ++k) {
        into[k].draws += from[k].draws;
        into[k].elements += from[k].elements;
        into[k].triangles += from[k].triangles;
        into[k].shaded += from[k].shaded;
        into[k].shaded_reordered += from[k].shaded_reordered;
    }
}

void json_reuse_kind(std::ostream& out, const FrameCensusReuseKind& kind) {
    out << "{\"blocks\":" << kind.blocks << ",\"hits\":" << kind.hits << ",\"bytes\":" << kind.bytes
        << ",\"hit_bytes\":" << kind.hit_bytes << '}';
}
void json_reuse(std::ostream& out, const FrameCensusUniformReuse& reuse) {
    out << "{\"nv2a\":"; json_reuse_kind(out, reuse.nv2a);
    out << ",\"fragment\":"; json_reuse_kind(out, reuse.fragment);
    out << ",\"fixed\":"; json_reuse_kind(out, reuse.fixed);
    out << '}';
}

// Follows the RHI target textures through a run, for the scenes per target size and the live target surfaces. A pass
// with no color target draws to the 640x480 back buffer.
class TargetTracker {
public:
    // Walks the frame's texture and pass commands in order. "" or the first broken rule.
    std::string observe(const FrameList& frame, FrameCensusStats& stats) {
        size_t creates = 0, destroys = 0, passes = 0;
        std::map<TargetSize, uint64_t> frame_passes;
        for (const Command command : frame.commands()) {
            if (command == Command::CreateTexture) {
                const auto& create = frame.texture_creates()[creates++];
                if (create.desc.usage == TextureUsage::Sampled) continue;
                const TargetSize size{create.desc.width, create.desc.height};
                const bool depth = create.desc.usage == TextureUsage::DepthTarget;
                live_[create.id] = {size, depth};
                auto& live = live_by_size_[size];
                auto& peak = stats.target_sizes[size];
                if (depth) peak.peak_live_depth = std::max(peak.peak_live_depth, ++live.second);
                else peak.peak_live_color = std::max(peak.peak_live_color, ++live.first);
                // RGBA8 and D24S8 both take 4 bytes a pixel.
                live_bytes_ += uint64_t(size.first) * size.second * 4;
                stats.peak_target_surface_bytes = std::max(stats.peak_target_surface_bytes, live_bytes_);
            } else if (command == Command::DestroyTexture) {
                const auto found = live_.find(frame.texture_destroys()[destroys++]);
                if (found == live_.end()) continue;
                auto& live = live_by_size_[found->second.size];
                if (found->second.depth) --live.second; else --live.first;
                live_bytes_ -= uint64_t(found->second.size.first) * found->second.size.second * 4;
                live_.erase(found);
            } else if (command == Command::BeginPass) {
                const Target target = frame.pass_target(passes++);
                TargetSize size = kBackBufferSize;
                if (target.color) {
                    const auto found = live_.find(target.color);
                    if (found == live_.end()) return "RHI census pass names an unknown color target";
                    size = found->second.size;
                }
                ++frame_passes[size];
            }
        }
        for (const auto& entry : frame_passes) {
            auto& scenes = stats.scenes_per_target_size[entry.first];
            scenes.total_passes += entry.second;
            scenes.peak_passes_per_frame = std::max(scenes.peak_passes_per_frame, entry.second);
        }
        return {};
    }
private:
    struct Live { TargetSize size; bool depth; };
    std::unordered_map<TextureId, Live> live_;
    std::map<TargetSize, std::pair<uint32_t, uint32_t>> live_by_size_;   // color, depth alive now
    uint64_t live_bytes_ = 0;
};
} // namespace

struct FrameCensus::State {
    State(size_t limit, FrameCensusWindows given) : limit(limit) {
        for (const auto& window : given) {
            FrameCensusWindowStats entry;
            entry.first = window.first; entry.last = window.second;
            windows.push_back(entry);
        }
    }
    size_t limit;
    FrameCensusStats stats;
    detail::TextureTable textures;
    // Virtual metadata capacity, not an increased hardware pool. A rejected
    // model stops accumulating peaks instead of treating missing images as free.
    gxm::TextureHeap heap{1u << 30, 65536, true};
    std::string model_error;
    std::map<std::vector<uint32_t>, size_t> shaders;
    std::vector<uint64_t> shader_draws;
    std::vector<VertexLayout> layouts;
    std::vector<Material> materials;
    std::vector<PipelineState> pipelines;
    std::vector<std::array<uint32_t,7>> samplers;
    std::vector<Combination> combinations;
    std::map<std::string, uint64_t> first_errors;
    std::map<std::string, uint64_t> domain_errors;
    PairModel generic_pairs, specialized_pairs;
    std::string pair_model_error;
    bool complete = true;
    size_t texture_creates = 0;
    // M17 S9.
    TargetTracker targets;
    std::vector<FrameCensusWindowStats> windows;
    DrawState previous;             // the last draw of any earlier frame or of this one
    bool have_previous = false;
    // M17 Task 23.
    gxm::m17::UniformPlanner planner;
    TextureArenaModel arena;
    PatchedModel patched;
};
FrameCensus::FrameCensus(size_t unique_limit, FrameCensusWindows windows)
    : state_(std::make_unique<State>(unique_limit, std::move(windows))) {}
FrameCensus::~FrameCensus() = default;
const FrameCensusStats& FrameCensus::stats() const { return state_->stats; }
const std::vector<FrameCensusWindowStats>& FrameCensus::windows() const { return state_->windows; }

bool FrameCensus::observe(const FrameList& frame, std::string& err) {
    auto& state = *state_;
    auto& stats = state.stats;
    err = validate(frame);
    if (!state.complete) err = "RHI census is incomplete after an earlier failure";
    if (err.empty() && stats.frames && frame.frame_number() <= stats.last_frame)
        err = "RHI census requires strictly increasing frame numbers";
    if (err.empty() && frame.texture_creates().size() > 65536 - state.texture_creates)
        err = "RHI census texture identity metadata limit exhausted";
    if (err.empty()) err = detail::apply_texture_commands(frame, state.textures);
    if (!err.empty()) { state.complete = false; return false; }
    state.texture_creates += frame.texture_creates().size();
    if (!stats.frames) stats.first_frame = frame.frame_number();
    else stats.frame_gaps += frame.frame_number() - stats.last_frame - 1;
    stats.last_frame = frame.frame_number();
    ++stats.frames;
    const auto diagnostic = gxm::diagnostic_error(frame);
    if (!diagnostic.empty()) ++state.first_errors[diagnostic];
    if (stats.vertex_pair_model_complete && !diagnostic.empty()) {
        stats.vertex_pair_model_complete=false;
        state.pair_model_error=diagnostic;
    }
    stats.peak_frame_geometry = std::max(stats.peak_frame_geometry, uint64_t(gxm::diagnostic_geometry_bytes(frame)));
    for (const auto& update : frame.texture_updates()) stats.upload_bytes += update.data.size;
    err = state.targets.observe(frame, stats);
    if (!err.empty()) { state.complete = false; return false; }
    std::vector<size_t> generic_frame_pairs, specialized_frame_pairs;
    FrameCensusSlotBytes frame_slot;
    FrameCensusChangeMix frame_mix;
    // Task 23: the swizzled texture arena follows the frame's commands, the keys come from the same walk, and the
    // planner forgets every block (blocks are never reused across frames, M17-D6).
    state.arena.begin_frame(stats.frames);
    TextureArenaVisitor arena_visitor{state.arena, stats.texture_arena};
    gxm::m17::walk_frame(frame, arena_visitor);
    state.patched.derive_frame(frame);
    state.planner.restart_reuse();
    const gxm::m17::Stats planner_before = state.planner.stats();
    uint64_t full_nv2a = 0, full_fragment = 0, full_fixed = 0;
    size_t draw_index = 0;
    uint64_t generated_aligned_bytes = 0;
    DrawState last_nv2a;             // the previous NV2A draw of this frame, for constant block reuse
    bool have_last_nv2a = false;
    bool first_draw_of_frame = true;
    FrameCensusShadingKinds frame_shading{};
    FrameCensusCulling frame_culling;
    FrameCensusVertexFamilies frame_families;
    std::vector<uint64_t> draw_shaded;   // each draw's shaded vertices, for the families once its key is derived
    NativeVertexFallback lowered;   // reused by every NV2A draw of the frame
    // Each draw's pass (the i-th Draw command after the n-th BeginPass) and pass type, for the switch count.
    std::vector<uint32_t> draw_pass;
    std::vector<PassType> draw_types;
    {
        uint32_t pass = 0;
        for (const Command command : frame.commands()) {
            if (command == Command::BeginPass) ++pass;
            if (command == Command::Draw) draw_pass.push_back(pass);
        }
    }
    for (const auto& draw : frame.draws()) {
        uint64_t drawn = 0;
        if (!add_shading(frame, draw, frame_shading, drawn)) {
            err = "RHI census: a draw's indices run past its index range"; state.complete = false; return false;
        }
        draw_shaded.push_back(drawn);
        if (draw.prim == Prim::TriangleList || draw.prim == Prim::TriangleStrip) {
            bool known = false;
            const bool outside = outside_clip_volume(frame, draw, lowered, known);
            if (!known) {
                ++frame_culling.unknown;
            } else {
                ++frame_culling.draws;
                frame_culling.shaded += drawn;
                if (outside) {
                    ++frame_culling.outside;
                    frame_culling.outside_shaded += drawn;
                }
            }
        }
        const auto mode = size_t(draw.program.vertex);
        if (mode >= stats.mode_draws.size()) {
            err = "RHI census invalid vertex mode"; state.complete = false; return false;
        }
        ++stats.draws; stats.vertices += draw.count;
        ++stats.mode_draws.at(mode); stats.mode_vertices.at(mode) += draw.count;
        stats.peak_draw_geometry = std::max(stats.peak_draw_geometry, uint64_t(gxm::diagnostic_draw_bytes(draw)));
        const auto layout = remember(state.layouts, draw.layout, state.limit, err);
        Material material{draw.program, {}};
        // Vertex uniforms do not select fragment programs. Keep only the
        // fixed pixel stage/alpha key or exact register-combiner structure.
        material.program.vertex = VertexMode::PreTransformed;
        material.program.lighting = false;
        for (unsigned stage = 0; stage < 2; ++stage) {
            material.program.tex_source[stage] = TexSource::UV0;
            material.program.tex_matrix[stage] = false;
        }
        if (draw.program.combiners) material.combiner = gxm::combiner_key(draw);
        const auto pixel = remember(state.materials, material, state.limit, err);
        const auto pipeline = remember(state.pipelines, draw.pipeline, state.limit, err);
        for (unsigned slot = 0; slot < 4; ++slot) if (program_reads_texture(draw.program, int(slot))) {
            const auto& sampler = draw.textures[slot].sampler;
            uint32_t bias_bits;
            std::memcpy(&bias_bits, &sampler.lod_bias, sizeof bias_bits);
            remember(state.samplers, std::array<uint32_t,7>{uint32_t(sampler.min), uint32_t(sampler.mag),
                uint32_t(sampler.mip), uint32_t(sampler.mipmaps), uint32_t(sampler.u), uint32_t(sampler.v), bias_bits},
                state.limit, err);
        }
        size_t shader = SIZE_MAX;
        bool native_accepted=false;
        if (draw.program.vertex == VertexMode::Nv2a) {
            std::string domain_error;
            native_accepted=native_vertex_bindings_supported(frame, draw, domain_error);
            if (native_accepted) ++stats.native_domain_accepted;
            else {
                ++stats.native_domain_rejected; ++state.domain_errors[domain_error];
                auto packed = draw;
                // Same owned CPU packing as VertexPrograms::prepare. Raw
                // admission fitting a slot does not prove its fallback fits.
                const uint64_t stride = (gxm::full_fragment(draw) ? 112u :
                    (program_reads_texture(draw.program, 0) ? 48u : 32u)) + (draw.prim == Prim::PointList ? 4u : 0u);
                const uint64_t bytes = uint64_t(draw.vertices.size / draw.layout.stride) * stride;
                packed.vertices.size = bytes > UINT32_MAX ? UINT32_MAX : uint32_t(bytes);
                stats.peak_numeric_fallback_draw_geometry = std::max(stats.peak_numeric_fallback_draw_geometry,
                    bytes > UINT32_MAX ? bytes : uint64_t(gxm::diagnostic_draw_bytes(packed)));
            }
            const auto& words = draw.vertex_data->shader().microcode();
            if (words.empty() || words.size() > 1024) {
                err = "RHI census requires bounded exact NV2A microcode";
            } else {
                auto found = state.shaders.find(words);
                if (found == state.shaders.end()) {
                    if (state.shaders.size() == state.limit) err = "RHI census shader metadata limit exhausted";
                    else {
                        shader = state.shaders.size();
                        state.shaders.emplace(words, shader);
                        state.shader_draws.push_back(0);
                    }
                } else shader = found->second;
                if (shader != SIZE_MAX) ++state.shader_draws[shader];
            }
        }
        if (!err.empty()) { state.complete = false; return false; }
        const auto& program = draw.program;
        const Combination key{layout, pixel, pipeline, shader, program.vertex, draw.prim,
            {unsigned(program.lighting), unsigned(program.tex_source[0]), unsigned(program.tex_source[1]),
             unsigned(program.tex_matrix[0]), unsigned(program.tex_matrix[1])}};
        const auto combination = remember(state.combinations, key, state.limit, err);
        if (!err.empty()) { state.complete = false; return false; }
        ++state.combinations[combination].draws;
        // ---- M17 S9: this draw's share of a slot, and what changed since the previous draw ----
        {
            DrawState now;
            now.layout = layout; now.material = pixel; now.shader = shader; now.mode = program.vertex;
            now.vertex_flags = key.vertex_flags;
            for (unsigned stage = 0; stage < 4; ++stage)
                if (program_reads_texture(program, int(stage))) now.textures[stage] = draw.textures[stage];
            now.blend = gxm::blend_key(draw.pipeline);
            now.depth_enable = draw.pipeline.depth_enable; now.depth_func = draw.pipeline.depth_func;
            now.depth_write = draw.pipeline.depth_write;
            const auto geometry = gxm::m17::plan_geometry(draw);
            if (geometry.was_split()) ++stats.split_draws;
            frame_slot.vertex_index_run_bytes += round_up_64(gxm::diagnostic_vertex_bytes(draw)) +
                                           round_up_64(geometry.arena_index_bytes);
            frame_slot.generated_line_index_bytes += geometry.generated_index_bytes;
            generated_aligned_bytes += round_up_64(geometry.generated_index_bytes);
            if (program.vertex == VertexMode::FixedFunction) {
                now.vertex_block = VertexBlock::Fixed; now.fixed_uniforms = draw.vertex_uniforms;
                frame_slot.fixed_vertex_uniform_bytes += kFixedVertexUniformBytes;
            } else if (program.vertex == VertexMode::Nv2a) {
                const auto& lowering = draw.vertex_data->lowering();
                now.bounded = &lowering != &draw.vertex_data->shader().lowered();
                const uint64_t bytes = !lowering.relative_constants ? round_up_64(16 * lowering.constants.size())
                                       : now.bounded               ? kPaddedRelativeConstantBytes
                                                                   : kRelativeConstantBytes;
                frame_slot.nv2a_constant_bytes += bytes;
                now.constant_generation = draw.vertex_data->constant_generation();
                if (bytes) now.vertex_block = VertexBlock::Nv2a;
                ++stats.nv2a_draws;
                if (have_last_nv2a && last_nv2a.vertex_block == VertexBlock::Nv2a && bytes &&
                    same_vertex_block(now, last_nv2a)) ++stats.nv2a_constant_block_reuses;
                last_nv2a = now; have_last_nv2a = true;
            }
            now.combiner_block = program.combiners;
            if (program.combiners) now.combiner = draw.combiner; else now.pixel = draw.pixel_uniforms;
            frame_slot.fragment_uniform_bytes += program.combiners ? kCombinerFragmentBytes : kPlainFragmentBytes;

            if (state.have_previous) {
                ++frame_mix.transitions;
                if (!same_program(now, state.previous)) ++frame_mix.program_changes;
                if (!same_textures(now, state.previous)) ++frame_mix.texture_changes;
                if (!(now.blend == state.previous.blend)) ++frame_mix.blend_changes;
                if (!same_depth(now, state.previous)) ++frame_mix.depth_changes;
            }
            // A new frame writes new blocks, so its first draw cannot reuse the previous frame's.
            const bool vertex_changed = now.vertex_block != VertexBlock::None &&
                (first_draw_of_frame || !state.have_previous || !same_vertex_block(now, state.previous));
            const bool fragment_changed = first_draw_of_frame || !state.have_previous ||
                !same_fragment_block(now, state.previous);
            if (vertex_changed) ++frame_mix.vertex_uniform_changes;
            if (fragment_changed) ++frame_mix.fragment_uniform_changes;
            if (vertex_changed || fragment_changed) ++frame_mix.uniform_buffer_changes;
            state.previous = now; state.have_previous = true; first_draw_of_frame = false;
        }
        // ---- Task 23: this draw's blocks through the real planner, and its programs ----
        {
            const auto& draw_keys = state.patched.keys(draw_index);
            if (program.vertex == VertexMode::FixedFunction) full_fixed += state.planner.fixed_block(draw.vertex_uniforms).bytes;
            else if (program.vertex == VertexMode::Nv2a) {
                // The program the key names: the bounded one when the draw's lowering is bounded.
                const bool bounded = &draw.vertex_data->lowering() != &draw.vertex_data->shader().lowered();
                full_nv2a += state.planner.nv2a_constants(*draw.vertex_data, bounded).bytes;
            }
            full_fragment += state.planner.fragment_block(draw_keys.fragment, draw).bytes;
            draw_types.push_back(pass_type(draw, draw_keys.fragment));
            {
                const auto& vertex_key = draw_keys.vertex;
                FrameCensusVertexFamily& family = vertex_key.family == gxm::m17::Family::FixedVertex ?
                    frame_families.fixed : vertex_key.lowering != gxm::m17::Lowering::Strict ?
                    frame_families.nv2a_bounded : frame_families.nv2a_strict;
                ++family.draws;
                family.shaded += draw_shaded.at(draw_index);
            }
            state.patched.note_draw(draw_index, layout, gxm::blend_key(draw.pipeline), stats.patched);
            ++draw_index;
        }
        if (stats.vertex_pair_model_complete && (program.vertex==VertexMode::FixedFunction || native_accepted)) {
            VertexPair pair; pair.source=shader;
            const bool bound=program.vertex==VertexMode::FixedFunction ?
                gxm::fixed_vertex_binding_plan(draw.layout,pair.bindings,state.pair_model_error) :
                gxm::vertex_binding_plan(draw.vertex_data->shader(),draw.layout,pair.bindings,state.pair_model_error);
            pair.blend=gxm::blend_key(draw.pipeline); pair.fragment=gxm::vertex_fragment(draw);
            bool modeled=bound && state.generic_pairs.add(pair,generic_frame_pairs,state.limit,state.pair_model_error);
            if (modeled) {
                pair.specialized=program.combiners && pair.fragment==gxm::VertexFragment::Full;
                if (pair.specialized) pair.combiner=material.combiner;
                modeled=state.specialized_pairs.add(pair,specialized_frame_pairs,state.limit,state.pair_model_error);
            }
            if (!modeled) stats.vertex_pair_model_complete=false;
        }
    }
    frame_slot.slot_bytes = frame_slot.vertex_index_run_bytes + frame_slot.nv2a_constant_bytes + generated_aligned_bytes +
                      frame_slot.fixed_vertex_uniform_bytes + frame_slot.fragment_uniform_bytes +
                      (frame.draws().empty() ? 0 : kSlotGuardBytes);
    // Task 23: the same frame with the planner's exact blocks (every one counted as a miss), and without the reused ones.
    FrameCensusSlotBytes full_slot = frame_slot;
    full_slot.nv2a_constant_bytes = full_nv2a;
    full_slot.fixed_vertex_uniform_bytes = full_fixed;
    full_slot.fragment_uniform_bytes = full_fragment;
    full_slot.slot_bytes = frame_slot.vertex_index_run_bytes + full_nv2a + generated_aligned_bytes + full_fixed +
                           full_fragment + (frame.draws().empty() ? 0 : kSlotGuardBytes);
    FrameCensusUniformReuse frame_reuse;
    frame_reuse.nv2a = reuse_since(planner_before.nv2a, state.planner.stats().nv2a);
    frame_reuse.fragment = reuse_since(planner_before.fragment, state.planner.stats().fragment);
    frame_reuse.fixed = reuse_since(planner_before.fixed, state.planner.stats().fixed);
    const uint64_t full_slot_with_reuse = full_slot.slot_bytes - reused_bytes(frame_reuse);
    {
        auto& full = stats.full_slot;
        max_slot(full.peak_frame, full_slot); sum_slot(full.total, full_slot);
        full.peak_slot_bytes = std::max(full.peak_slot_bytes, full_slot.slot_bytes);
        full.peak_slot_bytes_with_reuse = std::max(full.peak_slot_bytes_with_reuse, full_slot_with_reuse);
        full.total_slot_bytes_with_reuse += full_slot_with_reuse;
        add_reuse(full.reuse, frame_reuse);
    }
    state.patched.finish_frame(stats.patched);
    max_slot(stats.peak_frame_slot, frame_slot); sum_slot(stats.total_slot, frame_slot);
    stats.peak_slot_bytes = std::max(stats.peak_slot_bytes, frame_slot.slot_bytes);
    add_mix(stats.overall_mix, frame_mix);
    add_shading_kinds(stats.shading, frame_shading);
    add_culling(stats.culling, frame_culling);
    add_vertex_families(stats.vertex_families, frame_families);
    FrameCensusPassTypes frame_pass_types;
    if (draw_types.size() == draw_pass.size()) count_pass_types(draw_types, draw_pass, frame_pass_types);
    add_pass_types(stats.pass_types, frame_pass_types);
    for (auto& window : state.windows) {
        if (frame.frame_number() < window.first || frame.frame_number() > window.last) continue;
        ++window.frames; window.draws += frame.draws().size();
        add_mix(window.mix, frame_mix); max_slot(window.peak, frame_slot);
        window.peak_slot_bytes = std::max(window.peak_slot_bytes, frame_slot.slot_bytes);
        window.peak_frame_draws = std::max<uint64_t>(window.peak_frame_draws, frame.draws().size());
        max_slot(window.full_peak, full_slot);
        window.full_peak_slot_bytes = std::max(window.full_peak_slot_bytes, full_slot.slot_bytes);
        window.full_peak_slot_bytes_with_reuse = std::max(window.full_peak_slot_bytes_with_reuse, full_slot_with_reuse);
        add_reuse(window.reuse, frame_reuse);
        add_shading_kinds(window.shading, frame_shading);
        add_culling(window.culling, frame_culling);
        add_pass_types(window.pass_types, frame_pass_types);
        add_vertex_families(window.vertex_families, frame_families);
    }
    if (stats.vertex_pair_model_complete) {
        state.generic_pairs.finish(std::move(generic_frame_pairs));
        state.specialized_pairs.finish(std::move(specialized_frame_pairs));
        stats.generic_vertex_pairs=state.generic_pairs.counts;
        stats.specialized_vertex_pairs=state.specialized_pairs.counts;
    }
    stats.vertex_programs = state.shaders.size();
    stats.layouts = state.layouts.size(); stats.materials = state.materials.size();
    if (stats.texture_model_complete) {
        gxm::TexturePlan plan;
        // M16-D8: three in-flight geometry slots. Retire epoch N-3 before
        // N, matching a conservative three-submission fragment lifetime.
        const auto serial = stats.frames;
        if (!state.heap.prepare(frame, serial, serial > 3 ? serial - 3 : 0, plan, state.model_error))
            stats.texture_model_complete = false;
        else {
            for (const auto& write : plan.writes) if (write.copy_on_write) ++stats.cow_revisions;
            stats.peak_texture_bytes = state.heap.peak_bytes();
            stats.peak_texture_extent = state.heap.peak_extent();
            stats.peak_texture_images = state.heap.peak_images();
        }
    }
    return true;
}

void FrameCensus::write_json(std::ostream& out) const {
    const auto& s = *state_;
    const auto& n = s.stats;
    out << "{\"schema\":1,\"complete\":" << (s.complete ? "true" : "false")
        << ",\"timing_baseline\":false,\"gpu_qualification\":false,\"frames\":" << n.frames
        << ",\"first_frame\":" << n.first_frame << ",\"last_frame\":" << n.last_frame
        << ",\"frame_gaps\":" << n.frame_gaps << ",\"draws\":" << n.draws
        << ",\"submitted_elements\":" << n.vertices << ",\"mode_draws\":";
    json_numbers(out, n.mode_draws); out << ",\"mode_elements\":"; json_numbers(out, n.mode_vertices);
    out << ",\"native_domain_accepted\":" << n.native_domain_accepted
        << ",\"native_domain_rejected\":" << n.native_domain_rejected << ",\"native_domain_errors\":[";
    bool first_domain = true;
    for (const auto& error : s.domain_errors) {
        if (!first_domain) out << ',';
        first_domain = false;
        out << "{\"error\":"; json_string(out, error.first); out << ",\"draws\":" << error.second << '}';
    }
    out << ']';
    out << ",\"peak_frame_geometry\":" << n.peak_frame_geometry
        << ",\"peak_numeric_fallback_draw_geometry\":" << n.peak_numeric_fallback_draw_geometry
        << ",\"peak_draw_geometry\":" << n.peak_draw_geometry << ",\"upload_bytes\":" << n.upload_bytes
        << ",\"texture_model_complete\":" << (n.texture_model_complete ? "true" : "false")
        << ",\"texture_model_error\":"; json_string(out, s.model_error);
    out << ",\"fragment_lag\":3,\"peak_texture_bytes\":" << n.peak_texture_bytes
        << ",\"peak_texture_extent\":" << n.peak_texture_extent
        << ",\"peak_texture_images\":" << n.peak_texture_images << ",\"cow_revisions\":" << n.cow_revisions;
    out << ",\"vertex_pair_model\":{\"complete\":" << (n.vertex_pair_model_complete ? "true" : "false")
        << ",\"error\":"; json_string(out,s.pair_model_error);
    out << ",\"raw_bank_assumption\":\"all_recorded_programs_available\""
        << ",\"specialized_bank_assumption\":\"all_live_combiner_keys_available\""
        << ",\"numeric_cpu_fallbacks_excluded\":true,\"window_submissions\":3,\"generic\":";
    json_pair_counts(out,n.generic_vertex_pairs); out << ",\"specialized\":";
    json_pair_counts(out,n.specialized_vertex_pairs); out << '}';
    out << ",\"slot_model\":{\"alignment\":" << kSlotAlignment << ",\"guard_bytes\":" << kSlotGuardBytes
        << ",\"peak_frame\":"; json_slot(out, n.peak_frame_slot);
    out << ",\"peak_slot_bytes\":" << n.peak_slot_bytes << ",\"total\":"; json_slot(out, n.total_slot);
    out << ",\"nv2a_draws\":" << n.nv2a_draws << ",\"nv2a_constant_block_reuses\":" << n.nv2a_constant_block_reuses
        << ",\"split_draws\":" << n.split_draws << '}';
    out << ",\"change_mix\":"; json_mix(out, n.overall_mix);
    out << ",\"full_model\":{\"peak_frame\":"; json_slot(out, n.full_slot.peak_frame);
    out << ",\"peak_slot_bytes\":" << n.full_slot.peak_slot_bytes
        << ",\"peak_slot_bytes_with_reuse\":" << n.full_slot.peak_slot_bytes_with_reuse
        << ",\"total_slot_bytes_with_reuse\":" << n.full_slot.total_slot_bytes_with_reuse << ",\"total\":";
    json_slot(out, n.full_slot.total);
    out << ",\"uniform_reuse\":"; json_reuse(out, n.full_slot.reuse);
    out << '}';
    const auto& arena = n.texture_arena;
    out << ",\"texture_arena\":{\"granule\":" << kSlotAlignment << ",\"retire_lag_frames\":" << kRetireLagFrames
        << ",\"peak_live_bytes\":" << arena.peak_live_bytes << ",\"peak_bytes\":" << arena.peak_bytes
        << ",\"peak_live_images\":" << arena.peak_live_images << ",\"peak_images\":" << arena.peak_images
        << ",\"cow_revisions\":" << arena.cow_revisions << ",\"sampled_creates\":" << arena.sampled_creates
        << ",\"non_power_of_two_creates\":" << arena.non_power_of_two_creates << '}';
    const auto& patched = n.patched;
    out << ",\"patched_families\":{\"vertex_keys\":" << patched.vertex_keys
        << ",\"nv2a_strict_keys\":" << patched.nv2a_strict_keys << ",\"nv2a_bounded_keys\":" << patched.nv2a_bounded_keys
        << ",\"fixed_keys\":" << patched.fixed_keys << ",\"fragment_keys\":" << patched.fragment_keys
        << ",\"combiner_keys\":" << patched.combiner_keys << ",\"stage_keys\":" << patched.stage_keys
        << ",\"compat_added_fragment_keys\":" << patched.compat_added_fragment_keys
        << ",\"patched_vertex\":" << patched.patched_vertex << ",\"patched_fragment\":" << patched.patched_fragment
        << ",\"peak_frame_patched_vertex\":" << patched.peak_frame_patched_vertex
        << ",\"peak_frame_patched_fragment\":" << patched.peak_frame_patched_fragment << '}';
    out << ",\"scenes_per_target_size\":[";
    bool first_scene = true;
    for (const auto& entry : n.scenes_per_target_size) {
        if (!first_scene) out << ',';
        first_scene = false;
        out << "{\"width\":" << entry.first.first << ",\"height\":" << entry.first.second
            << ",\"total_passes\":" << entry.second.total_passes
            << ",\"peak_passes_per_frame\":" << entry.second.peak_passes_per_frame << '}';
    }
    out << "],\"target_sizes\":[";
    bool first_size = true;
    for (const auto& entry : n.target_sizes) {
        if (!first_size) out << ',';
        first_size = false;
        out << "{\"width\":" << entry.first.first << ",\"height\":" << entry.first.second
            << ",\"peak_live_color\":" << entry.second.peak_live_color
            << ",\"peak_live_depth\":" << entry.second.peak_live_depth << '}';
    }
    out << "],\"peak_target_surface_bytes\":" << n.peak_target_surface_bytes << ",\"windows\":[";
    bool first_window = true;
    for (const auto& window : s.windows) {
        if (!first_window) out << ',';
        first_window = false;
        out << "{\"first\":" << window.first << ",\"last\":" << window.last << ",\"frames\":" << window.frames
            << ",\"draws\":" << window.draws << ",\"peak_frame_draws\":" << window.peak_frame_draws
            << ",\"change_mix\":"; json_mix(out, window.mix);
        out << ",\"peak\":"; json_slot(out, window.peak);
        out << ",\"peak_slot_bytes\":" << window.peak_slot_bytes << ",\"full_peak\":";
        json_slot(out, window.full_peak);
        out << ",\"full_peak_slot_bytes\":" << window.full_peak_slot_bytes
            << ",\"full_peak_slot_bytes_with_reuse\":" << window.full_peak_slot_bytes_with_reuse << ",\"reuse\":";
        json_reuse(out, window.reuse);
        out << ",\"shading\":"; json_shading(out, window.shading);
        out << ",\"culling\":"; json_culling(out, window.culling);
        out << ",\"pass_types\":"; json_pass_types(out, window.pass_types);
        out << ",\"vertex_families\":"; json_vertex_families(out, window.vertex_families);
        out << '}';
    }
    out << ']';
    out << ",\"shading\":"; json_shading(out, n.shading);
    out << ",\"culling\":"; json_culling(out, n.culling);
    out << ",\"pass_types\":"; json_pass_types(out, n.pass_types);
    out << ",\"vertex_families\":"; json_vertex_families(out, n.vertex_families);
    out << ",\"vertex_programs\":[";
    bool first = true;
    for (const auto& entry : s.shaders) {
        if (!first) out << ',';
        first = false;
        out << "{\"id\":" << entry.second << ",\"draws\":" << s.shader_draws[entry.second] << ",\"words\":";
        json_numbers(out, entry.first); out << '}';
    }
    out << "],\"layouts\":["; first = true;
    for (const auto& layout : s.layouts) {
        if (!first) out << ',';
        first = false;
        out << "{\"stride\":" << layout.stride << ",\"attributes\":[";
        for (unsigned i = 0; i < layout.count; ++i) {
            if (i) out << ',';
            const auto& attribute = layout.attributes[i];
            json_numbers(out, std::array<unsigned,3>{unsigned(attribute.slot), unsigned(attribute.type), attribute.offset});
        }
        out << "]}";
    }
    out << "],\"materials\":["; first = true;
    for (const auto& material : s.materials) {
        if (!first) out << ',';
        first = false;
        const auto& p = material.program;
        out << "{\"combiners\":" << (p.combiners ? "true" : "false") << ",\"alpha_test\":" << unsigned(p.alpha_test)
            << ",\"texture_mask\":" << unsigned(p.combiner_textures) << ",\"key\":";
        json_numbers(out, material.combiner); out << ",\"stages\":[";
        for (unsigned i = 0; i < 2; ++i) {
            if (i) out << ',';
            const auto& stage = p.stages[i];
            json_numbers(out, std::array<unsigned,6>{unsigned(stage.color_op), unsigned(stage.color_arg1),
                unsigned(stage.color_arg2), unsigned(stage.alpha_op), unsigned(stage.alpha_arg1), unsigned(stage.alpha_arg2)});
        }
        out << "]}";
    }
    out << "],\"texture_creates\":" << s.texture_creates << ",\"samplers\":["; first = true;
    for (const auto& sampler : s.samplers) {
        if (!first) out << ',';
        first = false; json_numbers(out, sampler);
    }
    out << "],\"pipelines\":["; first = true;
    for (const auto& p : s.pipelines) {
        if (!first) out << ',';
        first = false;
        json_numbers(out, std::array<unsigned,18>{unsigned(p.blend_enable), unsigned(p.src), unsigned(p.dst),
            unsigned(p.blend_op), p.color_write_mask, unsigned(p.depth_enable), unsigned(p.depth_func),
            unsigned(p.depth_write), unsigned(p.stencil.enable), unsigned(p.stencil.func), p.stencil.ref,
            p.stencil.read_mask, p.stencil.write_mask, unsigned(p.stencil.fail), unsigned(p.stencil.depth_fail),
            unsigned(p.stencil.pass), unsigned(p.cull), unsigned(p.front_face)});
    }
    out << "],\"combinations\":["; first = true;
    for (const auto& combination : s.combinations) {
        if (!first) out << ',';
        first = false;
        out << "{\"layout\":" << combination.layout << ",\"material\":" << combination.material
            << ",\"pipeline\":" << combination.pipeline << ",\"shader\":";
        if (combination.shader == SIZE_MAX) out << "null"; else out << combination.shader;
        out << ",\"mode\":" << unsigned(combination.mode) << ",\"primitive\":" << unsigned(combination.primitive)
            << ",\"vertex_flags\":";
        json_numbers(out, combination.vertex_flags);
        out << ",\"draws\":" << combination.draws << '}';
    }
    out << "],\"first_diagnostic_error_per_frame\":["; first = true;
    for (const auto& error : s.first_errors) {
        if (!first) out << ',';
        first = false;
        out << "{\"error\":"; json_string(out, error.first); out << ",\"frames\":" << error.second << '}';
    }
    out << "]}\n";
}

namespace {
class CensusBackend final : public Backend {
public:
    CensusBackend(const std::filesystem::path& path, FrameCensusWindows windows)
        : report_(path, std::ios::trunc), census_(4096, std::move(windows)) {}
    bool ready() const { return bool(report_); }
    bool execute(const FrameList& frame, std::string& err) override {
        if (!report_) { err = "RHI census report write failed"; return false; }
        return census_.observe(frame, err);
    }
    const char* name() const override { return "null-census"; }
    void report_statistics() override {
        if (!reported_) {
            census_.write_json(report_); report_.flush(); reported_ = true;
            if (!report_) std::fprintf(stderr, "ERROR: RHI census report write failed\n");
        }
    }
private:
    std::ofstream report_;
    FrameCensus census_;
    bool reported_ = false;
};
}
std::unique_ptr<Backend> create_census_backend(const std::filesystem::path& path, std::string& err,
                                               FrameCensusWindows windows) {
    auto backend = std::make_unique<CensusBackend>(path, std::move(windows));
    if (!backend->ready()) { err = "cannot open RHI census report"; return {}; }
    return backend;
}
} // namespace rhi
