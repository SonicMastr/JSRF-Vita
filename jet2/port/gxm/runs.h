// Runs of a kept mesh's triangles that show nothing are not handed to the GPU (M34). A mesh's triangles, in their
// order, are cut into runs of consecutive ones. Of each run the scan of the mesh (scans.h) keeps a box of its
// positions. At a draw, a run is left out only when it provably shows nothing:
//
// - its box is behind the eye (w < 0 at every corner), or
// - its box is in front of the eye (w > 0) and outside one edge of the pixels the draw can reach.
//
// Runs that only face away are drawn: the test for them (M34) found 2.6 % of the triangles at Skyscraper and needed
// most of a run's data.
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

// A run's box, in steps of 1/255 of the mesh's box (MeshRuns::origin, step), rounded outwards: low <= every position <=
// high. 6 bytes of memory a run.
struct RunBytes {
    uint8_t low[3], high[3];   // x, y, z
};
static_assert(sizeof(RunBytes) == 6, "the test reads 8 bytes from the start of each");

// A mesh's runs as a draw reads them, in one piece of memory: this head, a line of the cache, then count + 1 RunBytes,
// the last one there so that 8 bytes may be read at every run. Pointer-free and of 4-byte parts, so it is copied as
// bytes (run_pass.h RunArena).
struct RunSet {
    float origin[3], step[3];   // a run's box: from origin + step * low to origin + step * high
    uint32_t triangles : 31;    // of the mesh; a strip's degenerate ones included
    uint32_t strip : 1;         // how the draws make triangles of the indices
    uint16_t count;             // of runs
    uint16_t run_triangles;     // every run's but the last's

    static size_t bytes_for(uint32_t count) { return sizeof(RunSet) + (count + 1) * sizeof(RunBytes); }
    size_t bytes() const { return bytes_for(count); }
    const RunBytes* boxes() const { return reinterpret_cast<const RunBytes*>(this + 1); }
    // The box of run `run`, from its record.
    void box_of(uint32_t run, double low[3], double high[3]) const {
        for (int axis = 0; axis < 3; ++axis) {
            low[axis] = origin[axis] + double(step[axis]) * boxes()[run].low[axis];
            high[axis] = origin[axis] + double(step[axis]) * boxes()[run].high[axis];
        }
    }
    // The triangles of run `run`: [first, last).
    void triangles_of(uint32_t run, uint32_t& first, uint32_t& last) const {
        first = run * run_triangles;
        last = first + run_triangles < triangles ? first + run_triangles : triangles;
    }
    // The indices a draw of the triangles [first, last) takes.
    DrawRange indices_of(uint32_t first, uint32_t last) const {
        if (strip) return {first, last - first + 2};
        return {first * 3, (last - first) * 3};
    }
};
static_assert(sizeof(RunSet) == 32 && alignof(RunSet) == 4, "a line of the cache, then the records");

// The runs of one mesh as build_runs makes them.
struct MeshRuns {
    CellOrder order = CellOrder::kNone;
    uint32_t run_triangles = 0;   // every run's but the last's
    uint32_t triangles = 0;       // of the mesh; a strip's degenerate ones included
    uint32_t count = 0;           // of runs
    float centre[3] = {}, half[3] = {};   // of the whole mesh
    std::vector<uint32_t> words;          // the RunSet with its records
    std::vector<uint32_t> indices;        // RunSettings::keep_indices

    const RunSet& set() const { return *reinterpret_cast<const RunSet*>(words.data()); }
    void box_of(uint32_t run, double low[3], double high[3]) const { set().box_of(run, low, high); }
    void triangles_of(uint32_t run, uint32_t& first, uint32_t& last) const { set().triangles_of(run, first, last); }
    DrawRange indices_of(uint32_t first, uint32_t last) const { return set().indices_of(first, last); }
};

// The runs of a mesh of `vertex_count` vertices, `stride_floats` floats apart, whose first float4 is the position.
// Null where they would be of no use or could not be trusted: a mesh of one run, a position that is not finite or
// whose w is not 1, or an index that names no vertex.
std::unique_ptr<MeshRuns> build_runs(const float* vertices, uint32_t stride_floats, uint32_t vertex_count,
                                     const uint32_t* indices, uint32_t index_count, const RunSettings& settings);

// The box of a whole mesh with runs. Its geometry keeps it beside what every draw reads of the object (objects.h), so
// that a mesh wholly in view or wholly out of it is decided without another line of memory.
struct RunBox {
    float centre[3] = {}, half[3] = {};
    uint16_t count = 0;                  // of runs
    CellOrder order = CellOrder::kNone;  // kNone: no runs
};
RunBox run_box_of(const MeshRuns* runs);   // of a null `runs`: no runs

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

// What the test needs of a draw, made once for the draws in a row that share it.
struct RunView {   // trivially copyable
    // The four edges side by side, lane i the edge i (left, right, top, bottom), for four of them at once: a point p in
    // front of the eye with x[i] p.x + y[i] p.y + z[i] p.z + one[i] < 0 is outside edge i.
    float x[4], y[4], z[4], one[4];
    float w[4];          // the clip w, as a row of the position
};
// `viewport`: gpu::Draw::viewport (x, y, width, height; width and height above 0).
RunView run_view(const ClipRows& clip, const float viewport[4], const PixelRect& pixels);

struct RunCounts {
    uint32_t outside_runs = 0, outside_triangles = 0;
};
enum class MeshSide : uint8_t {
    kWhole,   // no run can be left out: draw the mesh whole and look at none
    kOut,     // the whole mesh shows nothing
    kCut,     // in front of the eye, and an edge of the view cuts it: its runs are looked at
    kCross,   // the eye's plane cuts it: its runs are looked at, their side of the eye too
};
// The whole mesh against a view.
struct MeshTest {
    MeshSide side = MeshSide::kWhole;
    float edge_margin[4] = {}, w_margin = 0;   // for rounding, of the mesh's box: the runs' tests use them too
};
MeshTest test_mesh(const RunBox& box, const RunView& view);

// Sets bit n of mask (kRunWords words) for each run n that may show something, and clears the others. False when no run
// may: the whole mesh shows nothing. `mesh`: test_mesh of these runs' box in this view.
bool test_runs(const RunSet& runs, const RunView& view, const MeshTest& mesh, uint32_t* mask, RunCounts& counts);

// The ranges that draw the runs of `mask`, in order, joined across gaps of up to `gap` indices; at most `most`
// (1 or more), the last of which then runs to the last run of the mask. Returns how many.
uint32_t run_ranges(const RunSet& runs, const uint32_t* mask, uint32_t gap, DrawRange* out,
                    uint32_t most = kMaxDrawRanges);

// The vertices that only the triangles outside `ranges` use: what a draw of the ranges saves at least, the vertex reuse
// aside. Needs RunSettings::keep_indices. `scratch` is kept by the caller between calls.
uint32_t vertices_left_out(const MeshRuns& runs, const DrawRange* ranges, uint32_t range_count,
                           std::vector<uint8_t>& scratch);

}  // namespace jet2::gxm
