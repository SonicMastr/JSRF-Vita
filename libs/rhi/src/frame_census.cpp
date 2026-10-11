#include <rhi/frame_census.h>
#include <rhi/vertex_payload.h>
#include <rhi/native_vertices.h>
#include "gxm/combiner_bank.h"
#include "gxm/diagnostic_support.h"
#include "gxm/fixed_vertices.h"
#include "gxm/vertex_keys.h"
#include "texture_table.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <cstring>
#include <cstdio>
#include <map>
#include <ostream>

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
} // namespace

struct FrameCensus::State {
    explicit State(size_t limit) : limit(limit) {}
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
};
FrameCensus::FrameCensus(size_t unique_limit) : state_(std::make_unique<State>(unique_limit)) {}
FrameCensus::~FrameCensus() = default;
const FrameCensusStats& FrameCensus::stats() const { return state_->stats; }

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
    std::vector<size_t> generic_frame_pairs, specialized_frame_pairs;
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
    explicit CensusBackend(const std::filesystem::path& path) : report_(path, std::ios::trunc) {}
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
std::unique_ptr<Backend> create_census_backend(const std::filesystem::path& path, std::string& err) {
    auto backend = std::make_unique<CensusBackend>(path);
    if (!backend->ready()) { err = "cannot open RHI census report"; return {}; }
    return backend;
}
} // namespace rhi
