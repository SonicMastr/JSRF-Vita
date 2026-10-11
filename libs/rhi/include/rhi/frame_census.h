#pragma once
// M16-D1: a separate observer run, never a timing baseline or GPU qualification.
#include <rhi/rhi.h>
#include <array>
#include <iosfwd>
#include <filesystem>

namespace rhi {
struct FrameCensusPairStats {
    // Potential GXM fixed/native pairs with complete offline banks assumed.
    // Three-frame demand is a model, not measured GPU handle retirement.
    size_t unique_pairs = 0, peak_frame_pairs = 0, peak_three_frame_pairs = 0;
};
struct FrameCensusStats {
    // Vertex totals count submitted elements (including repeated indices).
    uint64_t frames = 0, draws = 0, vertices = 0;
    uint64_t first_frame = 0, last_frame = 0, frame_gaps = 0;
    uint64_t peak_frame_geometry = 0, peak_draw_geometry = 0;
    uint64_t peak_numeric_fallback_draw_geometry = 0;
    uint64_t upload_bytes = 0, cow_revisions = 0;
    std::array<uint64_t, 3> mode_draws{}, mode_vertices{};
    uint32_t peak_texture_bytes = 0, peak_texture_extent = 0;
    size_t peak_texture_images = 0;
    size_t vertex_programs = 0, layouts = 0, materials = 0;
    uint64_t native_domain_accepted = 0, native_domain_rejected = 0;
    bool texture_model_complete = true;
    FrameCensusPairStats generic_vertex_pairs, specialized_vertex_pairs;
    bool vertex_pair_model_complete = true;
};
class FrameCensus {
public:
    explicit FrameCensus(size_t unique_limit = 4096);
    ~FrameCensus();
    bool observe(const FrameList&, std::string& err);
    const FrameCensusStats& stats() const;
    void write_json(std::ostream&) const;
private:
    struct State;
    std::unique_ptr<State> state_;
};
// Opens the private report before guest execution. This backend records raw
// NV2A metadata but does not claim supports_nv2a_vertices() qualification.
std::unique_ptr<Backend> create_census_backend(const std::filesystem::path& path, std::string& err);
} // namespace rhi
