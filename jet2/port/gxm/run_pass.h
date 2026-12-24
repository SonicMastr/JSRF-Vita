// What JET2_GXM_RUNS asks and what draws of kept geometry with runs (runs.h) leave out. Two halves: the device's thread
// turns a draw into a request in its record (RunPass), and the thread that decides the draws (decider.h) tests the
// geometry's runs against it (RunTester) and writes the ranges into the record, which the render thread draws.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "gpu.h"
#include "runs.h"

namespace jet2::gxm {

enum class RunsMode : uint8_t {
    kOff,     // no runs are made and no draw is tested
    kCount,   // every draw of kept geometry with runs is tested; the draw is unchanged, one line a second says what
              // would be left out
    kDraw,    // the ranges that may show something are drawn
    kCheck,   // as kDraw, and a shot frame (JET2_SHOT_FRAMES) is drawn a second time whole, for comparing
};
// JET2_GXM_RUNS: "count", "1" and "check"; unset, "0" or anything else is off.
RunsMode runs_mode_named(const char* value);

// A draw record's count while it is drawn whole (records.h kDrawRuns).
constexpr uint32_t kDrawWhole = ~0u;

// What a draw record holds for its runs; `room` DrawRange follow it, of which the first `count` are drawn.
struct RunRequest {
    RunView view;
    uint32_t room = 0;
    uint32_t count = kDrawWhole;
};
static_assert(sizeof(RunRequest) % 4 == 0 && alignof(RunRequest) <= 4, "a record's part");

// What the requests came to, since the start: written by the thread that decides, read by the device's. 32 bits, which
// wrap (an 8-byte atomic needs a library the port does not link).
struct RunTally {
    std::atomic<uint32_t> draws{0}, without{0}, whole{0}, triangles{0}, facing{0}, outside{0}, runs{0}, ranges{0},
        drawn_indices{0}, indices{0}, vertices{0}, vertices_left{0}, us{0};
};

// Indices a gap of a draw's ranges may hold before the ranges split: one more sceGxmDraw costs about a microsecond of
// the render thread, and a vertex the GPU takes about 60 ns of its time (the device's 18 ms for 290,000).
constexpr uint32_t kDefaultRunGap = 48;

// The device's thread's half.
class RunPass {
public:
    // `size`: JET2_GXM_RUNS_SIZE, the triangles of a run; null or unreadable: kDefaultRunTriangles. `gap`:
    // JET2_GXM_RUNS_GAP, the indices drawn along rather than splitting a range; null: kDefaultRunGap.
    void configure(const char* mode, const char* size, const char* gap);
    RunsMode mode() const { return mode_; }
    uint32_t gap() const { return gap_; }
    // The line about the mode for the boot log.
    std::string mode_line() const;
    // How the runs of a new mesh are made: `topology` as gpu::Topology of its draws, or above it when not known;
    // `attributes` of its vertices, of which ATTR0 must be the first (the position). No runs otherwise.
    RunSettings settings(uint32_t topology, uint32_t attributes) const;

    // The request of a draw of kept geometry: false when it is drawn whole, because its program, its state or its size
    // is not one the test holds for. Such draws are counted.
    bool request(const gpu::Draw& draw, RunRequest& out);

    // A mesh got or lost `bytes` bytes of runs.
    void held(size_t bytes, bool added);

    // What the draws since the last report came to, over `frames` frames; false when there is nothing to say.
    bool report(uint64_t frames, const RunTally& tally, std::string& line);

private:
    static constexpr int kCounts = 13;   // RunTally's

    RunsMode mode_ = RunsMode::kOff;
    uint32_t run_triangles_ = kDefaultRunTriangles;
    uint32_t gap_ = kDefaultRunGap;
    uint32_t without_ = 0;          // kept draws with no request, since the start
    uint32_t last_[kCounts] = {};   // as of the last report
    uint32_t last_without_ = 0;
    uint32_t meshes_ = 0;
    uint64_t bytes_ = 0;
};

// The deciding thread's half.
class RunTester {
public:
    RunTester(RunsMode mode, uint32_t gap) : mode_(mode), gap_(gap) {}

    // Tests the draw's request against its geometry's runs (null: none) for the triangles the draw makes of the indices
    // (`order`). In the drawing modes the ranges go after the request and its count; else the request stays whole.
    // False when nothing of the draw may show, in the drawing modes: it is not played.
    bool test(const MeshRuns* runs, CellOrder order, uint32_t index_count, uint32_t vertex_count, RunRequest& request,
              DrawRange* ranges);

    const RunTally& tally() const { return tally_; }

private:
    const RunsMode mode_;
    const uint32_t gap_;
    RunTally tally_;
    uint32_t tests_ = 0;
    std::vector<uint8_t> scratch_;   // vertices_left_out's
};

}  // namespace jet2::gxm
