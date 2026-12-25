// The backend objects that Jet2's gpu.h only declares (struct Texture, Shader, Geometry), as both halves of the
// renderer see them. The device (gpu_gxm, on the device layer's thread) makes and frees them and owns their memory; the
// render thread reads them through the handles in the records and keeps what libgxm needs for each in `render`.
//
// Lifetime: an object is freed only after the render thread has completed (gpu_progress.h) a frame that was recorded
// after the object's release record. So when Sink::release_texture or release_geometry returns, the render thread
// must not look at the object again, and it may free what `render` points at then (libgxm structures are copied into
// the context or the scene: SDK reference, Graphics Internals Guide 3.10 and 4.10; memory the GPU reads is the
// device's and stays until the frame is done).
#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <vector>

#include "alpha.h"
#include "constant_plan.h"
#include "decider_memo.h"
#include "draw_census.h"
#include "geometry.h"
#include "region.h"
#include "runs.h"
#include "gpu.h"
#include "position_form.h"
#include "programs.h"
#include "targets.h"
#include "texture_facts.h"
#include "textures.h"

namespace jet2::gxm {
struct ScanJob;   // scan_queue.h
}

namespace gpu {

// What a scan of an object's data finds (scans.h) is "not known" until it is published, and each "not known" value
// proves nothing: min_alpha 0 (a lower bound of any alpha), no grid, a min_w of -1 (vertex_input takes it as unknown),
// a max_w of infinity, no zero_w bit, unknown boxes, no cells and no address values. The alpha facts (min_alpha, the
// grid, min_w, max_w, zero_w, boxes, cells, region memos) are the decisions' from the object's first record on
// (decider.h), and so on the recording thread (backend.h), as are address_values and row_memo; the other fields the
// device thread's. The render thread's census is given them in records (texture_facts.h).
struct Texture {
    TextureDesc desc;
    jet2::gxm::ScanJob* scan = nullptr;       // its scan under way (the device thread's); null: none
    // Exactly one of the two, by desc.target.
    jet2gxm::StoredTexture* stored = nullptr;  // a sampled texture: storage plan and memory (textures.h)
    jet2gxm::Target* target = nullptr;         // a colour target or depth buffer: layout and memory (targets.h)
    void* render = nullptr;                    // the render thread's
    uint8_t min_alpha = 0;                     // of every texel of every level (alpha.h); 0 too where not known
    // of a 2D texture with alpha below 255 somewhere and every level given (region.h); null for any other
    std::unique_ptr<jet2::gxm::AlphaGrid> alpha_grid;
    std::unique_ptr<jet2::gxm::TextureFacts> facts;   // the render thread's, for the census; null: not known
    // Names this texture with its min_alpha and grid for the kept answers (decider_memo.h): no two textures, and no two
    // contents of one, have the same number. Whoever changes either of them calls facts_changed().
    uint32_t facts_serial = jet2::gxm::next_facts_serial();
    void facts_changed() { facts_serial = jet2::gxm::next_facts_serial(); }
};

// gpu.h has no release of shaders, so these live as long as the device.
struct Shader {
    jet2::gxm::ShaderRef ref;
    // The same shader with the reference bank's programs (programs.h resolve_reference); ref when there is none.
    jet2::gxm::ShaderRef reference;
    // Uniform buffer 0 of the bank's program (the larger of its variants): the device gives every draw at least this
    // many bytes of constants, zero past what the game sends.
    uint16_t buffer_bytes = 0;
    uint8_t samplers = 0, cubes = 0;  // texture units the program samples, and which of those as cube maps
    // The same of the full program alone, which blur_is_off and scale_is_one read (scale_masks.h).
    uint8_t full_samplers = 0, full_cubes = 0;
    jet2::gxm::DiscardFacts discard;  // why the pixel program can discard (draw_census.h)
    jet2::gxm::AlphaFormula formula;       // of a pixel program's alpha (alpha.h)
    jet2::gxm::VertexAlpha vertex_alpha;   // of a vertex program's diffuse colour
    std::array<int8_t, 4> coordinates{{-1, -1, -1, -1}};   // and the attribute each coordinate set is (region.h)
    // Of a vertex program, the rows of its constants a draw reads; unknown (every row) with JET2_GXM_ROWS=all. The
    // render thread looks at `fixed` only: the rows every draw writes.
    jet2::gxm::ConstantPlan constants;
    // Of a vertex program, how it makes its position, while runs are made (JET2_GXM_RUNS); null: not linear in
    // ATTR0 alone (position_form.h).
    std::unique_ptr<jet2::gxm::PositionForm> position;
    void* render = nullptr;           // the render thread's
};

// Aligned to a cache line: the render thread reads `draw`, `ready` and `broken` at every draw, and they are its first.
struct alignas(32) Geometry {
    static constexpr float kNoW = std::numeric_limits<float>::infinity();   // max_w: not known
    jet2gxm::GeometryWords draw;            // of `kept` (keep()), written before the mesh's record
    std::atomic<bool> ready{false};         // its memory is written (resources.h)
    std::atomic<bool> broken{false};        // an index names a missing vertex: do not draw it
    jet2gxm::KeptGeometry* kept = nullptr;  // counts, stride, index width and memory (geometry.h)
    // Of JET2_GXM_RUNS: the whole mesh's box and its runs (in the RunPass's arena), in one line with nothing the render
    // thread writes, so that a mesh wholly in or wholly out of view is decided with no other memory of the mesh, and a
    // cut one reaches its runs from here (runs.h, run_pass.h). The recording thread's.
    jet2::gxm::RunBox run_box;
    const jet2::gxm::RunSet* run_set = nullptr;   // null: none
    jet2::gxm::ScanJob* scan = nullptr;       // as Texture's
    void keep(jet2gxm::KeptGeometry* geometry) {
        kept = geometry;
        if (geometry != nullptr) draw = jet2gxm::words_of(*geometry);
    }
    uint16_t zero_w = 0;                    // bit n: the w of float4 n is 0 at every vertex (min_w and max_w)
    void* render = nullptr;                 // the render thread's
    // The values of the components that vertex programs take a0 from, and the rows of the program that drew it last
    // (the recording thread's, backend.h fill_row_memo).
    std::vector<jet2::gxm::AddressColumn> address_values;
    jet2::gxm::RowMemo row_memo;
    uint32_t cells_bytes = 0;   // of triangle_cells, for the census (the device thread's)
    // the smallest w of each float4 of the vertices; -1: a NaN, or not known
    float min_w[16] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
    // and the largest; infinity for a float4 past the stride, or not known
    float max_w[16] = {kNoW, kNoW, kNoW, kNoW, kNoW, kNoW, kNoW, kNoW, kNoW, kNoW, kNoW, kNoW, kNoW, kNoW, kNoW, kNoW};
    jet2::gxm::CoordinateBox boxes[16];     // of each float4's x and y (region.h)
    std::vector<jet2::gxm::TriangleCells> triangle_cells;   // of the float4s whose cells say more than their box
    jet2::gxm::RegionMemo region_memo[4];   // per texture unit, the decisions' (region.h)
    std::unique_ptr<jet2::gxm::MeshRuns> runs;   // of JET2_GXM_RUNS=count, the indices its count needs; else null
    jet2::gxm::DecisionMemo decision_memo;  // their whole answer for the last sets of inputs (decider_memo.h)
};

// the line of a mesh a draw's runs test reads (run_box, run_set) is its second
static_assert(sizeof(void*) != 4 || (offsetof(Geometry, run_box) == 32 && offsetof(Geometry, run_set) == 60), "");

}  // namespace gpu
