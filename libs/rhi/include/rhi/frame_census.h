#pragma once
// M16-D1: a separate observer run, never a timing baseline or GPU qualification.
#include <rhi/rhi.h>
#include <array>
#include <iosfwd>
#include <filesystem>
#include <map>
#include <memory>
#include <utility>
#include <vector>

namespace rhi {
struct FrameCensusPairStats {
    // Potential GXM fixed/native pairs with complete offline banks assumed.
    // Three-frame demand is a model, not measured GPU handle retirement.
    size_t unique_pairs = 0, peak_frame_pairs = 0, peak_three_frame_pairs = 0;
};
// --rhi-census-windows: inclusive frame-number ranges {first, last} whose state-change mix and slot peaks the report
// lists on their own (the plan's M17 S9 census; the routes' gameplay windows).
using FrameCensusWindows = std::vector<std::pair<uint64_t, uint64_t>>;

// What one frame would put in a native GXM frame slot (spec M17-D5), every figure as if no block were ever reused.
// Runs and blocks are rounded up to 64 bytes each; the generated line indices alone are the exact 2*(count-1)*2 bytes
// of each LineStrip, and slot_bytes rounds them up like the rest.
struct FrameCensusSlotBytes {
    uint64_t vertex_index_run_bytes = 0;      // each draw's vertex run, plus its arena index run when it has one
    uint64_t nv2a_constant_bytes = 0;         // 3,072 for a relative-addressed program, else 16 per static binding
    uint64_t generated_line_index_bytes = 0;  // exact bytes, before rounding
    uint64_t fixed_vertex_uniform_bytes = 0;  // FixedFunction draws: VertexUniforms (352) rounded to 384
    uint64_t fragment_uniform_bytes = 0;      // upper bound: 576 for a combiner draw, 64 for any other
    uint64_t slot_bytes = 0;                  // all of the above (generated rounded per draw) plus the 16-byte guard
};
// How many times the state changes from one draw to the next (spec M17-D4's shadow would emit a call for each). The
// first draw of a frame always counts as a uniform buffer change: every frame writes new blocks.
struct FrameCensusChangeMix {
    uint64_t transitions = 0;           // draw pairs compared (a draw with a predecessor)
    uint64_t program_changes = 0;       // vertex mode, layout, vertex program, lowering or pixel material
    uint64_t texture_changes = 0;       // a texture or sampler the program reads
    uint64_t blend_changes = 0;         // gxm::BlendKey
    uint64_t depth_changes = 0;         // depth enable, function or write
    uint64_t uniform_buffer_changes = 0;  // vertex or fragment block differs (either one)
    uint64_t vertex_uniform_changes = 0, fragment_uniform_changes = 0;
};
// M17 Task 23, the full model: the S9 figures recomputed with the real portable M17 code (uniform_plan, texture_layout,
// program_keys) instead of upper bounds.
//
// Blocks of one kind the uniform planner (spec M17-D6) saw. `bytes` are the reservations, rounded to 64; `hit_bytes`
// are the part of them a reuse saved. A kind with nothing to upload (a program that reads no uniform) adds no block.
struct FrameCensusReuseKind {
    uint64_t blocks = 0, hits = 0, bytes = 0, hit_bytes = 0;
};
struct FrameCensusUniformReuse {
    FrameCensusReuseKind nv2a, fragment, fixed;
};
// A slot's bytes with every block counted as a miss (M17-D6 sizes slots that way), and the same frame's size once the
// planner's reuse is taken off.
struct FrameCensusFullSlot {
    FrameCensusSlotBytes peak_frame;          // per-field maxima; fragment blocks sized by fragment_layout()
    FrameCensusSlotBytes total;               // sums over all frames
    uint64_t peak_slot_bytes = 0;             // the largest frame, every block counted
    uint64_t peak_slot_bytes_with_reuse = 0;  // the largest frame once reused blocks are neither written nor reserved
    uint64_t total_slot_bytes_with_reuse = 0;
    FrameCensusUniformReuse reuse;            // UniformPlanner, restarted at every frame
};
// The texture arena (spec M17-D3, D7): sampled textures only, in the swizzled layout, each allocation rounded to 64
// bytes. A revision stays resident until the frame that last read it has retired (three frames, the slot lag).
struct FrameCensusTextureArena {
    uint64_t peak_live_bytes = 0;     // current revisions of the live textures
    uint64_t peak_bytes = 0;          // live plus revisions and destroyed textures still in flight: the arena's demand
    uint64_t peak_live_images = 0, peak_images = 0;
    uint64_t cow_revisions = 0;       // updates of a texture the GPU may still read
    uint64_t sampled_creates = 0;
    uint64_t non_power_of_two_creates = 0;   // the renderer refuses these (M17-D7); sized from their padded extents
};
// Bank entries and patched objects (spec M17-D10), counted over all frames. The bank holds the strict fallback of every
// bounded NV2A key, so `nv2a_strict_keys` includes those. A patched vertex program is a (bank vertex key, layout); a
// patched fragment program a (bank fragment key, blend key) at the one output format (RGBA8, M8-D3).
struct FrameCensusPatchedFamilies {
    uint64_t vertex_keys = 0, nv2a_strict_keys = 0, nv2a_bounded_keys = 0, fixed_keys = 0;
    uint64_t fragment_keys = 0, combiner_keys = 0, stage_keys = 0;
    uint64_t compat_added_fragment_keys = 0;   // fragment keys only --gxm-gles2-compat derives, beyond fragment_keys
    uint64_t patched_vertex = 0, patched_fragment = 0;
    uint64_t peak_frame_patched_vertex = 0, peak_frame_patched_fragment = 0;
};
// The vertices the SGX shades (rhi/vertex_reuse.h: its 12-index reuse FIFO), by draw kind (FrameCensusShadingKind),
// as the draws come and with their triangles reordered for the FIFO (a strip converted to a list first; a draw with no
// indices cannot be reordered, so its two counts are the same).
struct FrameCensusShading {
    uint64_t draws = 0, elements = 0, triangles = 0;
    uint64_t shaded = 0, shaded_reordered = 0;
};
enum class FrameCensusShadingKind : size_t { IndexedList, IndexedStrip, PlainList, PlainStrip, Other, Count };
using FrameCensusShadingKinds = std::array<FrameCensusShading, size_t(FrameCensusShadingKind::Count)>;

// Spec M18-D4.16: the culling test. The triangle draws, those every vertex of which lies outside one plane of the clip
// volume (x > w, x < -w, y > w, y < -w, z < 0 or z > w), which draw no pixel, and the vertices the reuse FIFO shades for
// each (FrameCensusShading's "as drawn"): the GPU shades a draw's vertices before it culls its triangles. `unknown`
// draws have no positions the census can compute (an NV2A program the CPU path refuses, a layout without a float
// position) and count in neither.
struct FrameCensusCulling {
    uint64_t draws = 0, outside = 0, unknown = 0;
    uint64_t shaded = 0, outside_shaded = 0;
};

// The pass types the GXM renderer gives the GPU, and the switches between them that make the ISP flush all (the SDK's
// GPU checklist: a primitive that does not discard, after one that does, stalls until the flushed pixels are shaded).
// A draw is `no_fragment` when it runs without a fragment program (spec M18-D4.14, D4.15), `masked` when its compiled
// program discards (its key's certified_alpha is not Always, M17-D20), `blended` when its blend reads the target, and
// `opaque` otherwise. `flush_all` counts a masked draw followed, in the same pass, by an opaque or blended one;
// `sorted_flush_all` is what a pass would count drawn opaque, then masked, then blended: one when it holds both masked
// and blended draws. A no_fragment draw neither starts nor ends a switch.
// Spec M27-D1: the vertices each vertex program family shades (FrameCensusShading's "as drawn" count) and its draws, by
// the family and lowering of the renderer's vertex key: `fixed` for the fixed-function and pre-transformed programs,
// `nv2a_strict` and `nv2a_bounded` for the NV2A programs by the lowering the draw selected (M16-D3a). The GPU's vertex
// time is these counts times each program's cost, and an NV2A program costs tens of times a fixed-function one.
struct FrameCensusVertexFamily {
    uint64_t draws = 0, shaded = 0;
};
struct FrameCensusVertexFamilies {
    FrameCensusVertexFamily fixed, nv2a_strict, nv2a_bounded;
};

struct FrameCensusPassTypes {
    uint64_t opaque = 0, masked = 0, blended = 0, no_fragment = 0;
    uint64_t flush_all = 0, sorted_flush_all = 0;
};

struct FrameCensusWindowStats {
    uint64_t first = 0, last = 0;       // the window as given
    uint64_t frames = 0, draws = 0;
    FrameCensusChangeMix mix;
    FrameCensusSlotBytes peak;          // per-field maximum over the window's frames
    uint64_t peak_slot_bytes = 0;
    uint64_t peak_frame_draws = 0;
    // Task 23's full model, over the window's frames.
    FrameCensusSlotBytes full_peak;
    uint64_t full_peak_slot_bytes = 0, full_peak_slot_bytes_with_reuse = 0;
    FrameCensusUniformReuse reuse;
    FrameCensusShadingKinds shading{};
    FrameCensusCulling culling;
    FrameCensusPassTypes pass_types;
    FrameCensusVertexFamilies vertex_families;
};
struct FrameCensusSceneStats {
    uint64_t total_passes = 0;
    uint64_t peak_passes_per_frame = 0;
};
struct FrameCensusTargetSize {
    uint32_t peak_live_color = 0, peak_live_depth = 0;   // RHI target textures alive at once, of this size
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
    // M17 S9. Per-field maxima over all frames; peak_slot_bytes is the largest single frame's slot_bytes, which the
    // per-field maxima may exceed (they can come from different frames).
    FrameCensusSlotBytes peak_frame_slot;
    uint64_t peak_slot_bytes = 0;
    FrameCensusSlotBytes total_slot;        // sums over all frames, for averages
    FrameCensusChangeMix overall_mix;
    uint64_t nv2a_draws = 0, nv2a_constant_block_reuses = 0;
    uint64_t split_draws = 0;               // draws over 65,536 vertices that GXM would draw in pieces
    // Passes per target size, the back buffer (640x480) included: one SceGxmRenderTarget serves a size (M17-D3).
    std::map<std::pair<uint32_t, uint32_t>, FrameCensusSceneStats> scenes_per_target_size;
    // The RHI target textures only (width, height), with the most alive at once, and the largest bytes they held.
    std::map<std::pair<uint32_t, uint32_t>, FrameCensusTargetSize> target_sizes;
    uint64_t peak_target_surface_bytes = 0;
    // M17 Task 23.
    FrameCensusFullSlot full_slot;
    FrameCensusTextureArena texture_arena;
    FrameCensusPatchedFamilies patched;
    FrameCensusShadingKinds shading{};
    FrameCensusCulling culling;
    FrameCensusPassTypes pass_types;
    FrameCensusVertexFamilies vertex_families;
};
class FrameCensus {
public:
    explicit FrameCensus(size_t unique_limit = 4096, FrameCensusWindows windows = {});
    ~FrameCensus();
    bool observe(const FrameList&, std::string& err);
    const FrameCensusStats& stats() const;
    const std::vector<FrameCensusWindowStats>& windows() const;
    void write_json(std::ostream&) const;
private:
    struct State;
    std::unique_ptr<State> state_;
};
// Opens the private report before guest execution. This backend records raw
// NV2A metadata but does not claim supports_nv2a_vertices() qualification.
std::unique_ptr<Backend> create_census_backend(const std::filesystem::path& path, std::string& err,
                                               FrameCensusWindows windows = {});
} // namespace rhi
