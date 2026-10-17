#include <rhi/frame_census.h>
#include <rhi/vertex_payload.h>
#include <rhi/native_vertices.h>
#include "gxm/combiner_bank.h"
#include "gxm/diagnostic_support.h"
#include "gxm/fixed_vertices.h"
#include "gxm/m17/geometry_plan.h"
#include "gxm/vertex_keys.h"
#include "texture_table.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <cstring>
#include <cstdio>
#include <map>
#include <ostream>
#include <unordered_map>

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
    uint64_t generated_aligned_bytes = 0;
    DrawState last_nv2a;             // the previous NV2A draw of this frame, for constant block reuse
    bool have_last_nv2a = false;
    bool first_draw_of_frame = true;
    for (const auto& draw : frame.draws()) {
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
                const uint64_t bytes = lowering.relative_constants ? kRelativeConstantBytes
                                                                   : round_up_64(16 * lowering.constants.size());
                frame_slot.nv2a_constant_bytes += bytes;
                now.bounded = &lowering != &draw.vertex_data->shader().lowered();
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
    max_slot(stats.peak_frame_slot, frame_slot); sum_slot(stats.total_slot, frame_slot);
    stats.peak_slot_bytes = std::max(stats.peak_slot_bytes, frame_slot.slot_bytes);
    add_mix(stats.overall_mix, frame_mix);
    for (auto& window : state.windows) {
        if (frame.frame_number() < window.first || frame.frame_number() > window.last) continue;
        ++window.frames; window.draws += frame.draws().size();
        add_mix(window.mix, frame_mix); max_slot(window.peak, frame_slot);
        window.peak_slot_bytes = std::max(window.peak_slot_bytes, frame_slot.slot_bytes);
        window.peak_frame_draws = std::max<uint64_t>(window.peak_frame_draws, frame.draws().size());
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
        out << ",\"peak_slot_bytes\":" << window.peak_slot_bytes << '}';
    }
    out << ']';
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
