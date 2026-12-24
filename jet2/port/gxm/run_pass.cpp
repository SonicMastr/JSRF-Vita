#include "run_pass.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "../profile/ab_switch.h"
#include "encode.h"
#include "geometry.h"
#include "objects.h"
#include "position_form.h"
#include "state.h"

namespace jet2::gxm {

namespace {

// M34: whether the runs of kept meshes are tested and only what may show drawn, with JET2_GXM_RUNS=1.
jet2::ab::Switch draw_runs("JET2_M34_RUNS");

constexpr uint32_t kConstantBytes = 4096;   // past every program's block: a header of 320 bytes and c[192]

}  // namespace

RunsMode runs_mode_named(const char* value) {
    if (value == nullptr) return RunsMode::kOff;
    if (std::strcmp(value, "count") == 0) return RunsMode::kCount;
    if (std::strcmp(value, "1") == 0 || std::strcmp(value, "auto") == 0) return RunsMode::kDraw;
    return std::strcmp(value, "check") == 0 ? RunsMode::kCheck : RunsMode::kOff;
}

void RunPass::configure(const char* mode, const char* size, const char* gap) {
    mode_ = runs_mode_named(mode);
    auto_ = mode != nullptr && std::strcmp(mode, "auto") == 0;
    testing_ = mode_ != RunsMode::kOff && !auto_;
    const long asked = size != nullptr ? std::strtol(size, nullptr, 10) : 0;
    run_triangles_ = asked > 0 ? std::clamp(static_cast<uint32_t>(asked), kMinRunTriangles, kMaxRunTriangles) & ~1u
                               : kDefaultRunTriangles;
    gap_ = gap != nullptr ? static_cast<uint32_t>(std::max(0l, std::strtol(gap, nullptr, 10))) : kDefaultRunGap;
}

std::string RunPass::mode_line() const {
    if (mode_ == RunsMode::kOff) return "gxm: kept meshes are drawn whole";
    const std::string runs = "gxm: runs of " + std::to_string(run_triangles_) + " triangles of kept meshes";
    if (mode_ == RunsMode::kCount) return runs + " are tested and counted; the draws are unchanged (JET2_GXM_RUNS=count)";
    if (auto_)
        return runs + " that show nothing are left out while the GPU's vertex job takes over " +
               std::to_string(kRunsOnVertexUs / 1000) + " ms, until it takes under " +
               std::to_string(kRunsOffVertexUs / 1000) + " (JET2_GXM_RUNS=auto)";
    return runs + " that show nothing are left out (JET2_GXM_RUNS=" + (mode_ == RunsMode::kCheck ? "check)" : "1)") +
           (mode_ == RunsMode::kCheck ? "; shot frames are drawn twice, again whole" : "");
}

RunSettings RunPass::settings(uint32_t topology, uint32_t attributes) const {
    RunSettings settings;
    if (mode_ == RunsMode::kOff || !(attributes & 1)) return settings;
    settings.order = topology == gpu::TOPOLOGY_TRIANGLES        ? CellOrder::kList
                     : topology == gpu::TOPOLOGY_TRIANGLE_STRIP ? CellOrder::kStrip
                                                                : CellOrder::kNone;
    settings.run_triangles = run_triangles_;
    settings.keep_indices = mode_ == RunsMode::kCount;
    return settings;
}

void RunPass::frame() {
    if (!auto_) return;
    const uint32_t us = vertex_job_us_.load(std::memory_order_relaxed);
    if (us > kRunsOnVertexUs) testing_ = true;
    else if (us < kRunsOffVertexUs) testing_ = false;
    ++frames_;
    testing_frames_ += testing_;
}

void RunPass::attach(const gpu::Draw& draw, DrawInfo& info) {
    if (!testing_) return;   // no mode, or auto while the GPU's vertex job is light
    const gpu::Geometry* const geometry = draw.geometry;
    if (geometry == nullptr) return;
    if (mode_ != RunsMode::kCount && !draw_runs.on()) return;
    // A draw that will not be tested is refused at once, from what every draw reads of its objects: the geometry's
    // box says whether it has runs and of which triangles (none: a mesh of one run, too).
    const CellOrder order = cell_order(draw.state);
    const gpu::Shader* const vertex = draw.vertexShader;
    const PositionForm* const form = vertex != nullptr ? vertex->position.get() : nullptr;
    const RunBox& box = geometry->run_box;
    if (order == CellOrder::kNone || box.order != order || form == nullptr || form->rows.size() > kMaxRunRows) {
        if (runs_counted(mode_)) count_untested(*geometry, order, form);
        return;
    }

    const auto* const constants = static_cast<const uint8_t*>(draw.vertexConstants);
    const uint32_t bytes = constants != nullptr ? draw.vertexConstantBytes : 0;
    uint32_t rows = 0;
    for (const uint16_t offset : form->rows) {
        float* const row = request_.rows[rows++];
        if (offset + kRunRowBytes <= bytes) {
            std::memcpy(row, constants + offset, kRunRowBytes);
        } else {   // past the game's constants the block is zero
            std::memset(row, 0, kRunRowBytes);
            if (offset < bytes) std::memcpy(row, constants + offset, bytes - offset);
        }
    }
    request_.head = RunRequest{};
    request_.head.rows = static_cast<uint8_t>(rows);
    // every other run at the most makes a range of its own
    request_.head.room = static_cast<uint8_t>(
        mode_ == RunsMode::kCount ? 0 : std::clamp((box.count + 1u) / 2, 1u, kMaxDrawRanges));
    info.runs = &request_.head;
}

void RunPass::count_untested(const gpu::Geometry& geometry, CellOrder order, const PositionForm* form) {
    const jet2gxm::GeometryPlan& plan = geometry.kept->plan;
    const uint32_t indices = plan.index_count;
    const uint32_t triangles = order == CellOrder::kList    ? indices / 3
                               : order == CellOrder::kStrip && indices > 2 ? indices - 2
                                                                           : 0;
    const Untested why = triangles == 0 ? Untested::kLines
                         : form == nullptr || form->rows.size() > kMaxRunRows ? Untested::kProgram
                         : triangles <= run_triangles_ ? Untested::kOneRun
                                                       : Untested::kOther;
    ++untested_[static_cast<int>(why)];
    untested_vertices_[static_cast<int>(why)] += plan.vertex_count;
}

void RunPass::held(size_t bytes, bool added) {
    const uint32_t size = static_cast<uint32_t>(bytes);
    if (added) {
        meshes_.fetch_add(1, std::memory_order_relaxed);
        bytes_.fetch_add(size, std::memory_order_relaxed);
    } else {
        meshes_.fetch_sub(1, std::memory_order_relaxed);
        bytes_.fetch_sub(size, std::memory_order_relaxed);
    }
}

bool RunPass::report(uint64_t frames, const RunTally& tally, std::string& line) {
    if (mode_ == RunsMode::kOff || frames == 0) return false;
    if (!runs_counted(mode_)) {
        const uint32_t meshes = meshes_.load(std::memory_order_relaxed);
        if (meshes == 0) return false;
        line = "gxm: runs: " + std::to_string(meshes) + " meshes hold " +
               std::to_string(bytes_.load(std::memory_order_relaxed)) +
               " bytes of runs (JET2_GXM_RUNS=count says what is left out)";
        if (auto_) {
            char state[128];
            const uint32_t us = vertex_job_us_.load(std::memory_order_relaxed);
            std::snprintf(state, sizeof state, "; auto: tested in %u of %u frames, the vertex job %u.%u ms",
                          static_cast<unsigned>(testing_frames_ - last_testing_frames_),
                          static_cast<unsigned>(frames_ - last_frames_), static_cast<unsigned>(us / 1000),
                          static_cast<unsigned>(us % 1000 / 100));
            line += state;
            last_frames_ = frames_;
            last_testing_frames_ = testing_frames_;
        }
        return true;
    }
    enum { kDraws, kLeftWhole, kCutMeshes, kTriangles, kOutside, kRunsLooked, kRanges, kDrawnIndices, kIndices,
           kVertices, kVerticesLeft, kUs, kUntestedDraws, kUntestedVertices, kViews };
    const std::atomic<uint32_t>* const counts[kCounts] = {
        &tally.draws,         &tally.whole,   &tally.cut,      &tally.triangles,     &tally.outside,
        &tally.runs,          &tally.ranges,  &tally.drawn_indices, &tally.indices,  &tally.vertices,
        &tally.vertices_left, &tally.us,      &tally.untested,      &tally.untested_vertices, &tally.views};
    uint32_t since[kCounts];
    for (int i = 0; i < kCounts; ++i) {
        const uint32_t now = counts[i]->load(std::memory_order_relaxed);
        since[i] = now - last_[i];
        last_[i] = now;
    }
    uint32_t without[kUntested], vertices[kUntested], all = 0;
    for (int i = 0; i < kUntested; ++i) {
        without[i] = untested_[i] - last_untested_[i];
        vertices[i] = untested_vertices_[i] - last_untested_vertices_[i];
        last_untested_[i] = untested_[i];
        last_untested_vertices_[i] = untested_vertices_[i];
    }
    without[static_cast<int>(Untested::kOther)] += since[kUntestedDraws];
    vertices[static_cast<int>(Untested::kOther)] += since[kUntestedVertices];
    for (const uint32_t n : without) all += n;
    const uint32_t meshes = meshes_.load(std::memory_order_relaxed);
    if (since[kDraws] == 0 && all == 0 && meshes == 0) return false;
    const auto a_frame = [frames](uint64_t n) { return static_cast<unsigned long long>((n + frames / 2) / frames); };
    char text[768];
    std::snprintf(text, sizeof text,
                  "gxm: runs: a frame %llu draws with runs (%llu kept without, %llu left out whole, %llu cut by the "
                  "view's edge), %llu triangles, %llu out of view; indices %llu of %llu, vertices only left out use "
                  "%llu of %llu; %llu runs tested, %llu ranges, %llu views made, test %.2f ms; without runs: program %llu (%llu "
                  "vertices), lines %llu (%llu), one run %llu (%llu), other %llu (%llu); %u meshes hold %llu bytes of "
                  "runs",
                  a_frame(since[kDraws]), a_frame(all), a_frame(since[kLeftWhole]), a_frame(since[kCutMeshes]),
                  a_frame(since[kTriangles]), a_frame(since[kOutside]), a_frame(since[kDrawnIndices]),
                  a_frame(since[kIndices]), a_frame(since[kVerticesLeft]), a_frame(since[kVertices]),
                  a_frame(since[kRunsLooked]), a_frame(since[kRanges]), a_frame(since[kViews]),
                  static_cast<double>(since[kUs]) / 1e3 / static_cast<double>(frames), a_frame(without[0]),
                  a_frame(vertices[0]), a_frame(without[1]), a_frame(vertices[1]), a_frame(without[2]),
                  a_frame(vertices[2]), a_frame(without[3]), a_frame(vertices[3]), meshes,
                  static_cast<unsigned long long>(bytes_.load(std::memory_order_relaxed)));
    line = text;
    return true;
}

RunTester::RunTester(RunsMode mode, uint32_t gap) : mode_(mode), gap_(gap), constants_(kConstantBytes) {}

const RunView* RunTester::view_of(const RunDraw& draw, const RunRequest& request) {
    const uint8_t* const rows = reinterpret_cast<const uint8_t*>(&request + 1);
    const size_t bytes = request.rows * kRunRowBytes;
    if (draw.form == made_of_.form && request.rows == made_of_.rows && draw.width == made_of_.width &&
        draw.height == made_of_.height && std::memcmp(draw.viewport, made_of_.viewport, sizeof made_of_.viewport) == 0 &&
        std::memcmp(&draw.scissor, &made_of_.scissor, sizeof made_of_.scissor) == 0 &&
        std::memcmp(rows, made_of_.constants, bytes) == 0)
        return view_given_ ? &view_ : nullptr;
    if (runs_counted(mode_)) tally_.views.fetch_add(1, std::memory_order_relaxed);
    made_of_.form = draw.form;
    made_of_.rows = request.rows;
    made_of_.width = draw.width;
    made_of_.height = draw.height;
    std::memcpy(made_of_.viewport, draw.viewport, sizeof made_of_.viewport);
    made_of_.scissor = draw.scissor;
    std::memcpy(made_of_.constants, rows, bytes);

    // what the draw can write: the scissor, widened to whole tiles (state.cpp set_scissor), within the target
    const long width = static_cast<long>(draw.width), height = static_cast<long>(draw.height);
    const long tile = kTilePixels;
    const long left = std::clamp<long>(draw.scissor.left, 0, width) / tile * tile;
    const long top = std::clamp<long>(draw.scissor.top, 0, height) / tile * tile;
    const long right = std::min<long>((std::clamp<long>(draw.scissor.right, 0, width) + tile - 1) / tile * tile, width);
    const long bottom =
        std::min<long>((std::clamp<long>(draw.scissor.bottom, 0, height) + tile - 1) / tile * tile, height);
    // two pixels more: the GPU rounds screen positions
    const PixelRect pixels{static_cast<float>(left - 2), static_cast<float>(top - 2), static_cast<float>(right + 2),
                           static_cast<float>(bottom + 2)};

    const std::vector<uint16_t>& offsets = draw.form->rows;
    for (uint32_t i = 0; i < request.rows; ++i)
        std::memcpy(constants_.data() + offsets[i], rows + i * kRunRowBytes, kRunRowBytes);
    ClipRows clip;
    view_given_ = clip_rows(*draw.form, constants_.data(), kConstantBytes, clip);
    if (!view_given_) return nullptr;
    view_ = run_view(clip, draw.viewport, pixels);
    return &view_;
}

void RunTester::test(const RunDraw& draw, RunRequest& request) {
    const auto add = [](std::atomic<uint32_t>& to, uint64_t n) {
        to.fetch_add(static_cast<uint32_t>(n), std::memory_order_relaxed);
    };
    const bool counting = runs_counted(mode_);
    const auto untested = [this, &add, &draw, counting] {
        if (!counting) return;
        add(tally_.untested, 1);
        add(tally_.untested_vertices, draw.plan->vertex_count);
    };
    if (draw.box->order == CellOrder::kNone || draw.order != draw.box->order) return untested();
    if (!(draw.viewport[2] > 0) || !(draw.viewport[3] > 0) || draw.width == 0 || draw.height == 0) return untested();
    // every 16th test is timed, and counted as 16: the clock costs about what a small mesh's test does
    const bool timed = counting && tests_++ % 16 == 0;
    const auto began = timed ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point();

    const RunView* const view = view_of(draw, request);
    if (view == nullptr) return untested();

    const bool drawing = mode_ != RunsMode::kCount;
    DrawRange counted[kMaxDrawRanges];
    DrawRange* const out = drawing ? ranges_of(&request) : counted;
    const uint32_t most = drawing ? request.room : kMaxDrawRanges;
    // The whole mesh first, by the box in the geometry: only a mesh the view cuts has its runs looked at.
    const MeshSide side = mesh_side(*draw.box, *view);
    RunCounts counts;
    uint32_t count = side == MeshSide::kOut ? 0 : kDrawWhole;
    if (side == MeshSide::kCut) {
        uint32_t mask[kRunWords];
        count = test_runs(*draw.runs, *view, mask, counts) ? run_ranges(*draw.runs, mask, gap_, out, most) : 0;
    }
    if (timed) {
        const auto took = std::chrono::steady_clock::now() - began;
        add(tally_.us, 16 * static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(took).count()));
    }

    if (drawing) request.count = count;
    if (!counting) return;

    add(tally_.draws, 1);
    add(tally_.whole, side == MeshSide::kOut || count == 0);
    add(tally_.cut, side == MeshSide::kCut);
    add(tally_.triangles, draw.runs->triangles);
    add(tally_.outside, side == MeshSide::kOut ? draw.runs->triangles : counts.outside_triangles);
    add(tally_.runs, side == MeshSide::kCut ? draw.runs->count : 0);
    add(tally_.ranges, count == kDrawWhole ? 1 : count);
    add(tally_.indices, draw.plan->index_count);
    uint64_t drawn = count == kDrawWhole ? draw.plan->index_count : 0;
    for (uint32_t i = 0; count != kDrawWhole && i < count; ++i) drawn += out[i].count;
    add(tally_.drawn_indices, drawn);
    add(tally_.vertices, draw.plan->vertex_count);
    if (!drawing && count != kDrawWhole && !draw.runs->indices.empty()) {
        add(tally_.vertices_left, vertices_left_out(*draw.runs, out, count, scratch_));
    }
}

}  // namespace jet2::gxm
