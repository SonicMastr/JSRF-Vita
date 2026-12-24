// Runs of a kept mesh's triangles that show nothing are not handed to the GPU (M34). A mesh's triangles, in their
// order, are cut into runs of consecutive ones. Of each run the scan of the mesh (scans.h) keeps a box of its
// positions and a cone of its triangles' normals. At a draw, a run is left out only when it provably shows nothing:
//
// - its box is behind the eye (w < 0 at every corner), or
// - its box is in front of the eye (w > 0) and outside one edge of the pixels the draw can reach, or
// - its box is in front of the eye and every one of its triangles faces the way the draw culls.
//
// The runs that are left are drawn in their order, neighbours joined, so the triangles the GPU sees are the mesh's
// own, in their own order and winding, less some that would have drawn no pixel. A run of which a corner may lie on or
// behind the eye's plane is only ever left out whole for lying behind it: then no rule of how the GPU clips or clamps
// w matters (libgxm clamps small w, state.cpp).
//
// The position is a linear function of the position attribute (position_form.h); clip rows say which. Pure C++.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "gpu.h"
#include "region.h"

namespace jet2::gxm {

// A range of a mesh's indices that a draw draws.
struct DrawRange {
    uint32_t first = 0, count = 0;
};
constexpr uint32_t kMaxDrawRanges = 32;   // of one draw; past it the rest is drawn as one

// How runs are made. A run holds `run_triangles` triangles (even, so that a strip's run begins at an even triangle and
// its winding holds), more where a mesh would otherwise have over kMaxRuns.
constexpr uint32_t kMaxRuns = 4096;
constexpr uint32_t kMinRunTriangles = 8, kMaxRunTriangles = 1024, kDefaultRunTriangles = 32;
constexpr uint32_t kRunWords = kMaxRuns / 32;   // of a mask of runs
struct RunSettings {
    CellOrder order = CellOrder::kNone;   // how the draws make triangles of the indices; kNone: no runs
    uint32_t run_triangles = kDefaultRunTriangles;
    bool keep_indices = false;            // for the count of the vertices only left out runs use
};

// Four runs, side by side, so that four are tested at once.
struct RunGroup {
    float centre[3][4], half[3][4];   // the box of the run's positions
    float axis[3][4];                 // the cone of its triangles' unit normals: its axis,
    float cone_cos[4], cone_sin[4];   // and its half angle; cos below -1: no cone, facing says nothing
    // the smallest and the largest n . (p - centre) over the run's triangles (n their unit normals, p their corners)
    float offset_min[4], offset_max[4];
    float radius[4];                  // of the box: its half diagonal
};

struct MeshRuns {
    CellOrder order = CellOrder::kNone;
    uint32_t run_triangles = 0;   // every run's but the last's
    uint32_t triangles = 0;       // of the mesh; a strip's degenerate ones included
    uint32_t count = 0;           // of runs
    float centre[3] = {}, half[3] = {};   // of the whole mesh
    std::vector<RunGroup> groups;         // (count + 3) / 4
    std::vector<uint32_t> indices;        // RunSettings::keep_indices

    size_t bytes() const { return sizeof *this + groups.size() * sizeof(RunGroup) + indices.size() * 4; }
    // The triangles of run `run`: [first, last).
    void triangles_of(uint32_t run, uint32_t& first, uint32_t& last) const;
    // The indices a draw of the triangles [first, last) takes.
    DrawRange indices_of(uint32_t first, uint32_t last) const;
};

// The runs of a mesh of `vertex_count` vertices, `stride_floats` floats apart, whose first float4 is the position.
// Null where they would be of no use or could not be trusted: a mesh of one run, a position that is not finite or
// whose w is not 1, an index that names no vertex, or a small mesh none of whose runs has a cone.
std::unique_ptr<MeshRuns> build_runs(const float* vertices, uint32_t stride_floats, uint32_t vertex_count,
                                     const uint32_t* indices, uint32_t index_count, const RunSettings& settings);

// ---- a draw ------------------------------------------------------------------------------------------------------

// The clip position a draw's vertex program makes, as dot(row, (p, 1)) of the position p: its x, y and w.
struct ClipRows {
    double x[4], y[4], w[4];
};

// The pixels of the target a draw can write: everything outside is never written. In the pixels of the viewport's
// transform, x right and y down.
struct PixelRect {
    float left = 0, top = 0, right = 0, bottom = 0;
};

// What the test needs of a draw, made once a draw.
struct RunView {   // trivially copyable: it goes in a draw record
    // Left, right, top, bottom: a point in front of the eye with dot(screen[i], (p, 1)) < 0 is outside that edge.
    float screen[4][4];
    float w[4];          // the clip w
    // The eye as a homogeneous point (the null vector of the clip rows' x, y, w), turned by the cull mode: a triangle of
    // normal n through p is culled when n . (eye.xyz - eye.w * p) < 0.
    float eye[4];
    uint32_t facing = 0;   // the draw culls a side
};
// `viewport`: gpu::Draw::viewport (x, y, width, height; width and height above 0). `cull`: gpu::State::cull.
RunView run_view(const ClipRows& clip, const float viewport[4], const PixelRect& pixels, uint8_t cull);

// How far, as a sine, the eye must be behind a triangle's plane for the triangle to count as facing away: the margin
// for the GPU's rounding. 1/64 (0.9 degrees) is far above what a float transform moves a vertex by (about 1e-6 of
// the distance), and above what the rasterizer's snapping turns a triangle by for all but tiny or needle-thin ones.
constexpr float kFacingSine = 1.0f / 64;

struct RunCounts {
    uint32_t facing_runs = 0, outside_runs = 0;
    uint32_t facing_triangles = 0, outside_triangles = 0;
};
// Sets bit n of mask (kRunWords words) for each run n that may show something, and clears the others. False when no run
// may: the whole mesh shows nothing.
bool test_runs(const MeshRuns& runs, const RunView& view, uint32_t* mask, RunCounts& counts);

// The ranges that draw the runs of `mask`, in order, joined across gaps of up to `gap` indices; at most `most`
// (1 or more), the last of which then runs to the last run of the mask. Returns how many.
uint32_t run_ranges(const MeshRuns& runs, const uint32_t* mask, uint32_t gap, DrawRange* out,
                    uint32_t most = kMaxDrawRanges);

// The vertices that only the triangles outside `ranges` use: what a draw of the ranges saves at least, the vertex reuse
// aside. Needs RunSettings::keep_indices. `scratch` is kept by the caller between calls.
uint32_t vertices_left_out(const MeshRuns& runs, const DrawRange* ranges, uint32_t range_count,
                           std::vector<uint8_t>& scratch);

}  // namespace jet2::gxm
