// What JET2_GXM_RUNS asks and what draws of kept geometry with runs (runs.h) leave out. All on the thread that records
// (backend.h: the encode thread, or the device layer's with JET2_GXM_ENCODE=inline), which owns the runs as it owns the
// alpha facts, in one call where the draw is recorded (RunPass::attach, from Backend::draw): the view of the constants
// its position depends on is made (draws in a row share it), the whole mesh is asked first and its runs only when an
// edge of the view or the eye's plane cuts it, and the ranges that may show go into the draw's record, which the render
// thread draws.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "gpu.h"
#include "runs.h"

namespace jet2::gxm {

struct DrawInfo;
struct PositionForm;

enum class RunsMode : uint8_t {
    kOff,     // no runs are made and no draw is tested
    kCount,   // every draw of kept geometry with runs is tested; the draw is unchanged, one line a second says what
              // would be left out
    kDraw,    // the ranges that may show something are drawn
    kCheck,   // as kDraw, and a shot frame (JET2_SHOT_FRAMES) is drawn a second time whole, for comparing
};
// JET2_GXM_RUNS: "count", "1", "auto" (kDraw, while the GPU's vertex job is heavy; unset is the same) and "check"; "0"
// or anything else is off.
RunsMode runs_mode_named(const char* value);

// A count of ranges that stands for the whole mesh.
constexpr uint32_t kDrawWhole = ~0u;
// The float4s of the constants a tested program's position reads at the most; a program that reads more is not tested.
constexpr uint32_t kMaxRunRows = 16;
constexpr uint32_t kRunRowBytes = 16;

// What a draw record holds for its runs (records.h kDrawRuns) when its mesh is not drawn whole: this, then `count`
// DrawRange, which are all that is drawn. A count of 0: nothing of the mesh may show.
struct RunList {
    uint32_t count = 0;
};
static_assert(sizeof(RunList) == 4 && alignof(RunList) == 4 && alignof(DrawRange) == 4, "a record's part");
inline uint32_t list_bytes(const RunList& list) {
    return static_cast<uint32_t>(sizeof list + list.count * sizeof(DrawRange));
}
inline const DrawRange* ranges_of(const RunList* list) { return reinterpret_cast<const DrawRange*>(list + 1); }

// JET2_GXM_RUNS=auto: the runs are tested only while the GPU's vertex job is what costs, by its mean over frames
// (scene_times.h): on above the first, off below the second. With them on the job is about a fifth shorter (15.5 ms of
// 19.2 at Skyscraper), so the limits are far enough apart not to chase each other.
constexpr uint32_t kRunsOnVertexUs = 15000, kRunsOffVertexUs = 11000;

// Why a draw of kept geometry is not tested.
enum class Untested : uint8_t {
    kProgram,   // its vertex program's position is not linear in ATTR0 (position_form.h)
    kLines,     // not triangles, or wireframe
    kOneRun,    // the mesh is no longer than a run
    kOther,     // its mesh has no runs for another reason, or they are of another topology than the draw's, or its
                // constants give no view
    kCount_,
};
constexpr int kUntested = static_cast<int>(Untested::kCount_);

// Whether the mode counts what the tests came to (and reads the clock): drawing does neither.
inline bool runs_counted(RunsMode mode) { return mode == RunsMode::kCount || mode == RunsMode::kCheck; }

// Indices a gap of a draw's ranges may hold before the ranges split: one more sceGxmDraw costs about a microsecond of
// the render thread, and a vertex the GPU takes about 60 ns of its time (the device's 18 ms for 290,000).
constexpr uint32_t kDefaultRunGap = 48;

// The kept meshes' RunSets, side by side in chunks of their own: a draw's test then reads its mesh's few lines among
// other meshes', in few pages, not a line here and there in the heap. Taken and given back on the recording thread, or
// on the device layer's for a mesh scanned at its creation (locked); read without a lock, as a set never moves.
class RunArena {
public:
    static constexpr uint32_t kChunkBytes = 64 * 1024;
    // A copy of `set` in the arena, starting a line of the cache; null when there is no memory for it.
    const RunSet* add(const RunSet& set);
    void remove(const RunSet* set);   // one of add's; null is ignored
    uint32_t bytes() const { return bytes_.load(std::memory_order_relaxed); }   // of the sets there now

private:
    struct alignas(32) Line {
        uint8_t bytes[32];
    };
    static constexpr uint32_t kChunkLines = kChunkBytes / sizeof(Line);
    static uint32_t lines_of(const RunSet& set) { return static_cast<uint32_t>((set.bytes() + sizeof(Line) - 1) / sizeof(Line)); }
    struct Span {
        uint32_t first, lines;
    };
    struct Chunk {
        std::unique_ptr<Line[]> lines;
        std::vector<Span> free;   // in order, none next to another
    };
    std::mutex mutex_;
    std::vector<Chunk> chunks_;
    std::atomic<uint32_t> bytes_{0};
};

class RunPass {
public:
    RunPass();
    // `size`: JET2_GXM_RUNS_SIZE, the triangles of a run; null or unreadable: kDefaultRunTriangles. `gap`:
    // JET2_GXM_RUNS_GAP, the indices drawn along rather than splitting a range; null: kDefaultRunGap.
    void configure(const char* mode, const char* size, const char* gap);
    RunsMode mode() const { return mode_; }
    // The line about the mode for the boot log.
    std::string mode_line() const;
    // How the runs of a new mesh are made: `topology` as gpu::Topology of its draws, or above it when not known;
    // `attributes` of its vertices, of which ATTR0 must be the first (the position). No runs otherwise.
    RunSettings settings(uint32_t topology, uint32_t attributes) const;

    // Where the render side writes the mean of the frames' vertex jobs.
    std::atomic<uint32_t>* vertex_job_us() { return &vertex_job_us_; }
    // Once a frame, on the recording thread: whether the next frame's draws are tested.
    void frame();
    // Whether the draws are tested now: a draw then asks early for the line of its mesh that attach reads.
    bool testing() const { return testing_; }
    // Called for every draw before it is recorded: tests the draw's runs and, when not all of the mesh is to be drawn,
    // gives `info.runs` the ranges. They last until the next call.
    void attach(const gpu::Draw& draw, DrawInfo& info);

    // A mesh whose scan made runs (`geometry.runs`): they move into the arena, and what only a count needs stays. On the
    // recording thread, or on the device layer's for a mesh scanned at its creation, before any record names it.
    void keep(gpu::Geometry& geometry);
    void drop(gpu::Geometry& geometry);   // and out again, at its release; a mesh without runs is left alone

    // What the draws since the last report came to, over `frames` frames (drawing: only how many meshes hold runs, and
    // with auto how often they were tested); false when there is nothing to say. The device layer's thread calls it
    // once the recording half has settled (GxmDevice::stats).
    bool report(uint64_t frames, std::string& line);

private:
    // The counting modes' sums since the start (32 bits, which wrap).
    enum Sum {
        kDraws,
        kLeftWhole,
        kCutMeshes,   // draws whose mesh an edge or the eye's plane cuts; only theirs has its runs looked at
        kTriangles,
        kOutside,
        kRunsLooked,
        kRanges,
        kDrawnIndices,
        kIndices,
        kVertices,
        kVerticesLeft,
        kUs,
        kViews,   // views made; the other draws shared the one of the draw before
        kSums
    };
    // Of the counting modes: why a draw of kept geometry is not tested.
    void count_untested(const gpu::Geometry& geometry, CellOrder order, const PositionForm* form);
    // The view of the constants the draw's position reads, under its viewport, scissor and target, or null when they
    // give no clip rows. Draws in a row mostly share all of it (the stage's meshes have one matrix), so it is worked
    // out once for them.
    const RunView* view_of(const gpu::Draw& draw, const PositionForm& form);
    void count(const gpu::Geometry& geometry, MeshSide side, const RunCounts& counts, uint32_t ranges);

    RunsMode mode_ = RunsMode::kOff;
    bool auto_ = false;      // JET2_GXM_RUNS=auto
    bool testing_ = false;   // the draws are tested now: all attach looks at while they are not
    std::atomic<uint32_t> vertex_job_us_{0};
    uint32_t frames_ = 0, testing_frames_ = 0;             // of frame(), with auto_
    uint32_t last_frames_ = 0, last_testing_frames_ = 0;   // as of the last report
    uint32_t run_triangles_ = kDefaultRunTriangles;
    uint32_t gap_ = kDefaultRunGap;

    // What info.runs points at.
    struct {
        RunList head;
        DrawRange ranges[kMaxDrawRanges];
    } list_;
    // What view_ was made of: of the constants, the rows the position reads.
    struct {
        const PositionForm* form = nullptr;
        float viewport[4] = {};
        RECT scissor = {};
        uint32_t width = 0, height = 0;
        float rows[kMaxRunRows][4] = {};
    } made_of_;
    RunView view_{};
    bool view_given_ = false;          // made_of_ gave clip rows
    std::vector<uint8_t> constants_;   // the rows where the program reads them
    uint32_t tests_ = 0;

    uint32_t sums_[kSums] = {}, last_[kSums] = {};
    uint32_t untested_[kUntested] = {}, untested_vertices_[kUntested] = {};   // since the start
    uint32_t last_untested_[kUntested] = {}, last_untested_vertices_[kUntested] = {};
    std::vector<uint8_t> scratch_;          // vertices_left_out's
    RunArena arena_;                        // of keep()
    std::atomic<uint32_t> meshes_{0};       // with runs in it
};

}  // namespace jet2::gxm
