// What JET2_GXM_RUNS asks and what a draw of kept geometry with runs (runs.h) leaves out. The device's thread's.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "gpu.h"
#include "runs.h"

namespace jet2::gxm {

enum class RunsMode : uint8_t {
    kOff,     // no runs are made and no draw is tested
    kCount,   // runs are made and every draw of them tested; the draw is unchanged, one line a second says what would be
};
// JET2_GXM_RUNS: unset, "0" or anything else unknown is off; "count" counts.
RunsMode runs_mode_named(const char* value);

class RunPass {
public:
    // `size`: JET2_GXM_RUNS_SIZE, the triangles of a run; null or unreadable: kDefaultRunTriangles. `gap`:
    // JET2_GXM_RUNS_GAP, the indices drawn along rather than splitting a range; null: kDefaultRunGap.
    void configure(const char* mode, const char* size, const char* gap);
    RunsMode mode() const { return mode_; }
    // The line about the mode for the boot log.
    std::string mode_line() const;
    // How the runs of a new mesh are made: `topology` as gpu::Topology of its draws, or above it when not known;
    // `attributes` of its vertices, of which ATTR0 must be the first (the position). No runs otherwise.
    RunSettings settings(uint32_t topology, uint32_t attributes) const;

    // Counts and, in kCount, tests a draw that is not left out for another reason. Kept geometry only.
    void count(const gpu::Draw& draw, uint64_t (*now_ns)());

    // A mesh got or lost runs.
    void held(const MeshRuns& runs, bool added);

    // What the draws since the last report came to, over `frames` frames; false when nothing was drawn or held.
    bool report(uint64_t frames, std::string& line);

private:
    struct Totals {
        uint64_t draws = 0, without = 0, whole = 0;   // tested; kept draws without runs; with every run left out
        uint64_t triangles = 0, facing = 0, outside = 0;
        uint64_t runs = 0, ranges = 0, drawn_indices = 0, indices = 0, vertices = 0, vertices_left = 0;
        uint64_t ns = 0;
    };

    RunsMode mode_ = RunsMode::kOff;
    uint32_t run_triangles_ = kDefaultRunTriangles;
    uint32_t gap_;
    Totals totals_;
    uint32_t meshes_ = 0;
    uint64_t bytes_ = 0;
    std::vector<uint8_t> scratch_;   // vertices_left_out's
};

// Indices a gap of a draw's ranges may hold before the ranges split: one more sceGxmDraw costs about a microsecond of
// the render thread, and a vertex the GPU takes about 60 ns of its time (the device's 18 ms for 290,000).
constexpr uint32_t kDefaultRunGap = 48;

// The ranges of the draw of kept geometry with runs (`ranges`: kMaxDrawRanges), and how many; false when the draw is
// drawn whole, because its program, its topology or its state is not one the test holds for. A draw of which nothing
// may show has zero ranges.
bool draw_ranges(const gpu::Draw& draw, uint32_t gap, DrawRange* ranges, uint32_t& count, RunCounts& counts);

}  // namespace jet2::gxm
