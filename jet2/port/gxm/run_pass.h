// What JET2_GXM_RUNS asks and what draws of kept geometry with runs (runs.h) leave out. All on the thread that records
// (backend.h: the encode thread, or the device layer's with JET2_GXM_ENCODE=inline), which owns the runs as it owns the
// alpha facts. Two halves. Where the draw is recorded, one call (RunPass::attach, from Backend::draw) sees whether the
// draw can be tested and puts the rows of the constants its position depends on into the draw's record. Where the draw
// is decided (decider.h), the view of those rows is made (draws in a row share it), the whole mesh is asked first and
// its runs only when an edge of the view cuts it (RunTester), and the ranges are written into the record, which the
// render thread draws.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "gpu.h"
#include "runs.h"

namespace jet2::gxm {

struct DrawInfo;
struct PositionForm;
}  // namespace jet2::gxm
namespace jet2gxm {
struct GeometryPlan;
}
namespace jet2::gxm {

enum class RunsMode : uint8_t {
    kOff,     // no runs are made and no draw is tested
    kCount,   // every draw of kept geometry with runs is tested; the draw is unchanged, one line a second says what
              // would be left out
    kDraw,    // the ranges that may show something are drawn
    kCheck,   // as kDraw, and a shot frame (JET2_SHOT_FRAMES) is drawn a second time whole, for comparing
};
// JET2_GXM_RUNS: "count", "1", "auto" (kDraw, while the GPU's vertex job is heavy) and "check"; unset, "0" or anything
// else is off.
RunsMode runs_mode_named(const char* value);

// A draw record's count while it is drawn whole (records.h kDrawRuns).
constexpr uint32_t kDrawWhole = ~0u;
// The float4s of the constants a record carries at most; a program whose position reads more is not tested.
constexpr uint32_t kMaxRunRows = 16;

// What a draw record holds for its runs: this, then `rows` float4s of the constants (the position form's rows, in its
// order), then `room` DrawRange, of which the first `count` are drawn.
struct RunRequest {
    uint32_t count = kDrawWhole;   // the decisions'
    uint8_t rows = 0;
    uint8_t room = 0;
    uint16_t unused = 0;
};
static_assert(sizeof(RunRequest) == 8 && alignof(RunRequest) == 4, "a record's part");
constexpr uint32_t kRunRowBytes = 16;
// Of a request: its bytes without the ranges, and where those are.
inline uint32_t request_bytes(const RunRequest& request) {
    return static_cast<uint32_t>(sizeof request) + request.rows * kRunRowBytes;
}
inline DrawRange* ranges_of(RunRequest* request) {
    return reinterpret_cast<DrawRange*>(reinterpret_cast<uint8_t*>(request) + request_bytes(*request));
}
inline const DrawRange* ranges_of(const RunRequest* request) {
    return reinterpret_cast<const DrawRange*>(reinterpret_cast<const uint8_t*>(request) + request_bytes(*request));
}

// JET2_GXM_RUNS=auto: the runs are tested only while the GPU's vertex job is what costs, by its mean over frames
// (scene_times.h): on above the first, off below the second. With them on the job is about a fifth shorter (15.5 ms of
// 19.2 at Skyscraper), so the limits are far enough apart not to chase each other.
constexpr uint32_t kRunsOnVertexUs = 15000, kRunsOffVertexUs = 11000;

// Why a draw of kept geometry is not tested.
enum class Untested : uint8_t {
    kProgram,   // its vertex program's position is not linear in ATTR0 (position_form.h)
    kLines,     // not triangles, or wireframe
    kOneRun,    // the mesh is no longer than a run
    kOther,     // its mesh has no runs for another reason, or they are of another topology than the draw's
    kCount_,
};
constexpr int kUntested = static_cast<int>(Untested::kCount_);

// Whether the mode counts what the requests came to (and reads the clock): drawing does neither.
inline bool runs_counted(RunsMode mode) { return mode == RunsMode::kCount || mode == RunsMode::kCheck; }

// What the requests came to, since the start: written where the draws are decided, read by the device layer's thread. 32 bits, which
// wrap (an 8-byte atomic needs a library the port does not link).
struct RunTally {
    // `cut`: draws whose mesh the view's edge cuts; only theirs has its runs looked at (`runs`)
    std::atomic<uint32_t> draws{0}, whole{0}, cut{0}, triangles{0}, outside{0}, runs{0}, ranges{0}, drawn_indices{0},
        indices{0}, vertices{0}, vertices_left{0}, us{0};
    std::atomic<uint32_t> views{0};   // views made; the other draws shared the one of the draw before
    // the requests it could not test (Untested::kOther)
    std::atomic<uint32_t> untested{0}, untested_vertices{0};
};

// Indices a gap of a draw's ranges may hold before the ranges split: one more sceGxmDraw costs about a microsecond of
// the render thread, and a vertex the GPU takes about 60 ns of its time (the device's 18 ms for 290,000).
constexpr uint32_t kDefaultRunGap = 48;

// The half where a draw is recorded.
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

    // Where the render side writes the mean of the frames' vertex jobs.
    std::atomic<uint32_t>* vertex_job_us() { return &vertex_job_us_; }
    // Once a frame, on the recording thread: whether the next frame's draws are tested.
    void frame();
    // Called for every draw before it is recorded: gives `info.runs` a request when the draw's runs are to be tested.
    // The request lasts until the next call.
    void attach(const gpu::Draw& draw, DrawInfo& info);

    // A mesh got or lost `bytes` bytes of runs: on the recording thread, or on the device layer's for a mesh scanned at
    // its creation, before any record names it.
    void held(size_t bytes, bool added);

    // What the draws since the last report came to, over `frames` frames (drawing: only how many meshes hold runs);
    // false when there is nothing to say. The device
    // layer's thread calls it once the recording half has settled (GxmDevice::stats).
    bool report(uint64_t frames, const RunTally& tally, std::string& line);

private:
    static constexpr int kCounts = 15;   // RunTally's
    // Of the counting modes: why a draw of kept geometry is not tested.
    void count_untested(const gpu::Geometry& geometry, CellOrder order, const PositionForm* form);

    RunsMode mode_ = RunsMode::kOff;
    bool auto_ = false;      // JET2_GXM_RUNS=auto
    bool testing_ = false;   // the draws are tested now: all attach looks at while they are not
    std::atomic<uint32_t> vertex_job_us_{0};
    uint32_t frames_ = 0, testing_frames_ = 0;             // of frame(), with auto_
    uint32_t last_frames_ = 0, last_testing_frames_ = 0;   // as of the last report
    uint32_t run_triangles_ = kDefaultRunTriangles;
    uint32_t gap_ = kDefaultRunGap;
    struct {
        RunRequest head;
        float rows[kMaxRunRows][4];
    } request_{};
    uint32_t untested_[kUntested] = {}, untested_vertices_[kUntested] = {};   // since the start
    uint32_t last_[kCounts] = {};                                              // as of the last report
    uint32_t last_untested_[kUntested] = {}, last_untested_vertices_[kUntested] = {};
    std::atomic<uint32_t> meshes_{0}, bytes_{0};   // of held()
};

// A draw as it is tested.
struct RunDraw {
    const PositionForm* form;        // the vertex program's
    const RunBox* box;               // the geometry's
    const MeshRuns* runs;            // the geometry's, or null; read only for a mesh the view cuts, or to count
    CellOrder order;                 // the triangles the draw makes of the indices
    const float* viewport;           // 4: gpu::Draw::viewport
    RECT scissor;
    uint32_t width, height;          // of the target
    const jet2gxm::GeometryPlan* plan;   // the geometry's counts, read to count only
};

// The half where a draw is decided.
class RunTester {
public:
    RunTester(RunsMode mode, uint32_t gap);

    // Tests the request's draw against its geometry's runs. In the drawing modes the count and the ranges go into the
    // request; else it stays whole.
    void test(const RunDraw& draw, RunRequest& request);

    const RunTally& tally() const { return tally_; }

private:
    // The view of the request's rows under the draw's viewport and scissor, or null when they give no clip rows. Draws
    // in a row mostly share all of it (the stage's meshes have one matrix), so it is worked out once for them.
    const RunView* view_of(const RunDraw& draw, const RunRequest& request);

    const RunsMode mode_;
    const uint32_t gap_;
    RunTally tally_;
    uint32_t tests_ = 0;
    std::vector<uint8_t> constants_;   // the request's rows where the program reads them
    // What view_ was made of.
    struct {
        const PositionForm* form = nullptr;
        float viewport[4] = {};
        RECT scissor = {};
        uint32_t width = 0, height = 0, rows = 0;
        uint8_t constants[kMaxRunRows * kRunRowBytes] = {};
    } made_of_;
    RunView view_{};
    bool view_given_ = false;   // made_of_ gave clip rows
    std::vector<uint8_t> scratch_;     // vertices_left_out's
};

}  // namespace jet2::gxm
