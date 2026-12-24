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
    if (std::strcmp(value, "1") == 0) return RunsMode::kDraw;
    return std::strcmp(value, "check") == 0 ? RunsMode::kCheck : RunsMode::kOff;
}

void RunPass::configure(const char* mode, const char* size, const char* gap) {
    mode_ = runs_mode_named(mode);
    const long asked = size != nullptr ? std::strtol(size, nullptr, 10) : 0;
    run_triangles_ = asked > 0 ? std::clamp(static_cast<uint32_t>(asked), kMinRunTriangles, kMaxRunTriangles) & ~1u
                               : kDefaultRunTriangles;
    gap_ = gap != nullptr ? static_cast<uint32_t>(std::max(0l, std::strtol(gap, nullptr, 10))) : kDefaultRunGap;
}

std::string RunPass::mode_line() const {
    if (mode_ == RunsMode::kOff) return "gxm: kept meshes are drawn whole";
    const std::string runs = "gxm: runs of " + std::to_string(run_triangles_) + " triangles of kept meshes";
    if (mode_ == RunsMode::kCount) return runs + " are tested and counted; the draws are unchanged (JET2_GXM_RUNS=count)";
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

void RunPass::attach(const gpu::Draw& draw, DrawInfo& info) {
    const gpu::Geometry* const geometry = draw.geometry;
    if (mode_ == RunsMode::kOff || geometry == nullptr) return;
    if (mode_ != RunsMode::kCount && !draw_runs.on()) return;
    const jet2gxm::GeometryPlan& plan = geometry->kept->plan;
    const auto untested = [this, &plan](Untested why) {
        ++untested_[static_cast<int>(why)];
        untested_vertices_[static_cast<int>(why)] += plan.vertex_count;
    };
    const uint32_t indices = plan.index_count;
    const uint32_t triangles = draw.state.topology == gpu::TOPOLOGY_TRIANGLES ? indices / 3
                               : draw.state.topology == gpu::TOPOLOGY_TRIANGLE_STRIP && indices > 2 ? indices - 2
                                                                                                    : 0;
    if (triangles == 0 || draw.state.wireframe) return untested(Untested::kLines);
    const gpu::Shader* const vertex = draw.vertexShader;
    if (vertex == nullptr || !vertex->position || vertex->position->rows.size() > kMaxRunRows)
        return untested(Untested::kProgram);
    if (triangles <= run_triangles_) return untested(Untested::kOneRun);
    if (!geometry->runs) return untested(Untested::kOther);

    const auto* const constants = static_cast<const uint8_t*>(draw.vertexConstants);
    const uint32_t bytes = constants != nullptr ? draw.vertexConstantBytes : 0;
    uint32_t rows = 0;
    for (const uint16_t offset : vertex->position->rows) {
        float* const row = request_.rows[rows++];
        if (offset + kRunRowBytes <= bytes) {
            std::memcpy(row, constants + offset, kRunRowBytes);
        } else {   // past the game's constants the block is zero
            std::memset(row, 0, kRunRowBytes);
            if (offset < bytes) std::memcpy(row, constants + offset, bytes - offset);
        }
    }
    // every other run at the most makes a range of its own
    const uint32_t runs = (triangles + run_triangles_ - 1) / run_triangles_;
    request_.head = RunRequest{};
    request_.head.rows = static_cast<uint8_t>(rows);
    request_.head.room =
        static_cast<uint8_t>(mode_ == RunsMode::kCount ? 0 : std::clamp((runs + 1) / 2, 1u, kMaxDrawRanges));
    info.runs = &request_.head;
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
    const std::atomic<uint32_t>* const counts[kCounts] = {
        &tally.draws,         &tally.whole,   &tally.triangles,     &tally.facing,   &tally.outside,
        &tally.runs,          &tally.ranges,  &tally.drawn_indices, &tally.indices,  &tally.vertices,
        &tally.vertices_left, &tally.us,      &tally.untested,      &tally.untested_vertices};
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
    without[static_cast<int>(Untested::kOther)] += since[12];
    vertices[static_cast<int>(Untested::kOther)] += since[13];
    for (const uint32_t n : without) all += n;
    const uint32_t meshes = meshes_.load(std::memory_order_relaxed);
    if (since[0] == 0 && all == 0 && meshes == 0) return false;
    const auto a_frame = [frames](uint64_t n) { return static_cast<unsigned long long>((n + frames / 2) / frames); };
    char text[768];
    std::snprintf(text, sizeof text,
                  "gxm: runs: a frame %llu draws with runs (%llu kept without, %llu left out whole), %llu triangles, "
                  "%llu facing away, %llu out of view; indices %llu of %llu, vertices only left out use %llu of %llu; "
                  "%llu runs tested, %llu ranges, test %.2f ms; without runs: program %llu (%llu vertices), lines "
                  "%llu (%llu), one run %llu (%llu), other %llu (%llu); %u meshes hold %llu bytes of runs",
                  a_frame(since[0]), a_frame(all), a_frame(since[1]), a_frame(since[2]), a_frame(since[3]),
                  a_frame(since[4]), a_frame(since[7]), a_frame(since[8]), a_frame(since[10]), a_frame(since[9]),
                  a_frame(since[5]), a_frame(since[6]),
                  static_cast<double>(since[11]) / 1e3 / static_cast<double>(frames), a_frame(without[0]),
                  a_frame(vertices[0]), a_frame(without[1]), a_frame(vertices[1]), a_frame(without[2]),
                  a_frame(vertices[2]), a_frame(without[3]), a_frame(vertices[3]), meshes,
                  static_cast<unsigned long long>(bytes_.load(std::memory_order_relaxed)));
    line = text;
    return true;
}

RunTester::RunTester(RunsMode mode, uint32_t gap) : mode_(mode), gap_(gap), constants_(kConstantBytes) {}

void RunTester::test(const RunDraw& draw, RunRequest& request) {
    const auto add = [](std::atomic<uint32_t>& to, uint64_t n) {
        to.fetch_add(static_cast<uint32_t>(n), std::memory_order_relaxed);
    };
    const auto untested = [this, &add, &draw] {
        add(tally_.untested, 1);
        add(tally_.untested_vertices, draw.vertex_count);
    };
    if (draw.runs == nullptr || draw.order != draw.runs->order) return untested();
    if (!(draw.viewport[2] > 0) || !(draw.viewport[3] > 0) || draw.width == 0 || draw.height == 0) return untested();
    // every 16th test is timed, and counted as 16: the clock costs about what a small mesh's test does
    const bool timed = tests_++ % 16 == 0;
    const auto began = timed ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point();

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

    const uint8_t* const rows = reinterpret_cast<const uint8_t*>(&request + 1);
    const std::vector<uint16_t>& offsets = draw.form->rows;
    for (uint32_t i = 0; i < request.rows; ++i)
        std::memcpy(constants_.data() + offsets[i], rows + i * kRunRowBytes, kRunRowBytes);
    ClipRows clip;
    if (!clip_rows(*draw.form, constants_.data(), kConstantBytes, clip)) return untested();
    const RunView view = run_view(clip, draw.viewport, pixels, draw.cull);

    uint32_t mask[kRunWords];
    RunCounts counts;
    DrawRange counted[kMaxDrawRanges];
    const bool drawing = mode_ != RunsMode::kCount;
    DrawRange* const out = drawing ? ranges_of(&request) : counted;
    const uint32_t most = drawing ? request.room : kMaxDrawRanges;
    const uint32_t count = test_runs(*draw.runs, view, mask, counts) ? run_ranges(*draw.runs, mask, gap_, out, most) : 0;
    if (timed) {
        const auto took = std::chrono::steady_clock::now() - began;
        add(tally_.us, 16 * static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(took).count()));
    }

    add(tally_.draws, 1);
    add(tally_.whole, count == 0);
    add(tally_.triangles, draw.runs->triangles);
    add(tally_.facing, counts.facing_triangles);
    add(tally_.outside, counts.outside_triangles);
    add(tally_.runs, draw.runs->count);
    add(tally_.ranges, count);
    add(tally_.indices, draw.index_count);
    uint64_t drawn = 0;
    for (uint32_t i = 0; i < count; ++i) drawn += out[i].count;
    add(tally_.drawn_indices, drawn);
    add(tally_.vertices, draw.vertex_count);
    if (drawing) {
        request.count = count;
    } else if (!draw.runs->indices.empty()) {
        add(tally_.vertices_left, vertices_left_out(*draw.runs, out, count, scratch_));
    }
}

}  // namespace jet2::gxm
