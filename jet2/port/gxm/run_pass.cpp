#include "run_pass.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "objects.h"
#include "position_form.h"
#include "state.h"

namespace jet2::gxm {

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

bool RunPass::request(const gpu::Draw& draw, RunRequest& out) {
    const gpu::Geometry* const geometry = draw.geometry;
    const gpu::Shader* const vertex = draw.vertexShader;
    const auto whole = [this] {
        ++without_;
        return false;
    };
    if (mode_ == RunsMode::kOff || geometry == nullptr) return false;
    if (geometry->runs_bytes == 0 || vertex == nullptr || !vertex->position || draw.state.wireframe) return whole();
    // the triangles of the mesh, which bound its runs; a mesh of one run keeps none
    const uint32_t indices = geometry->kept->plan.index_count;
    const uint32_t triangles = draw.state.topology == gpu::TOPOLOGY_TRIANGLES ? indices / 3
                               : draw.state.topology == gpu::TOPOLOGY_TRIANGLE_STRIP && indices > 2 ? indices - 2
                                                                                                    : 0;
    const uint32_t runs = (triangles + run_triangles_ - 1) / run_triangles_;
    // what the draw can write: the scissor, widened to whole tiles (state.cpp set_scissor), within the target
    const gpu::Texture* const target = draw.colour != nullptr ? draw.colour : draw.depth;
    if (target == nullptr || !(draw.viewport[2] > 0) || !(draw.viewport[3] > 0)) return whole();
    const long width = static_cast<long>(target->desc.width), height = static_cast<long>(target->desc.height);
    const long tile = kTilePixels;
    const long left = std::clamp<long>(draw.scissor.left, 0, width) / tile * tile;
    const long top = std::clamp<long>(draw.scissor.top, 0, height) / tile * tile;
    const long right = std::min<long>((std::clamp<long>(draw.scissor.right, 0, width) + tile - 1) / tile * tile, width);
    const long bottom =
        std::min<long>((std::clamp<long>(draw.scissor.bottom, 0, height) + tile - 1) / tile * tile, height);
    // two pixels more: the GPU rounds screen positions
    const PixelRect pixels{static_cast<float>(left - 2), static_cast<float>(top - 2), static_cast<float>(right + 2),
                           static_cast<float>(bottom + 2)};
    ClipRows clip;
    if (!clip_rows(*vertex->position, draw.vertexConstants,
                   draw.vertexConstants != nullptr ? draw.vertexConstantBytes : 0, clip))
        return whole();
    out.view = run_view(clip, draw.viewport, pixels, draw.state.cull);
    // every other run at the most makes a range of its own
    out.room = mode_ == RunsMode::kCount ? 0 : std::clamp((runs + 1) / 2, 1u, kMaxDrawRanges);
    out.count = kDrawWhole;
    return true;
}

void RunPass::held(size_t bytes, bool added) {
    meshes_ = added ? meshes_ + 1 : meshes_ - 1;
    bytes_ = added ? bytes_ + bytes : bytes_ - bytes;
}

bool RunPass::report(uint64_t frames, const RunTally& tally, std::string& line) {
    if (mode_ == RunsMode::kOff || frames == 0) return false;
    const std::atomic<uint32_t>* const counts[kCounts] = {
        &tally.draws,  &tally.without,       &tally.whole,   &tally.triangles, &tally.facing,
        &tally.outside, &tally.runs,         &tally.ranges,  &tally.drawn_indices,
        &tally.indices, &tally.vertices,     &tally.vertices_left, &tally.us};
    uint32_t since[kCounts];
    for (int i = 0; i < kCounts; ++i) {
        const uint32_t now = counts[i]->load(std::memory_order_relaxed);
        since[i] = now - last_[i];
        last_[i] = now;
    }
    const uint32_t without = without_ - last_without_ + since[1];
    last_without_ = without_;
    if (since[0] == 0 && meshes_ == 0) return false;
    const auto a_frame = [frames](uint64_t n) { return static_cast<unsigned long long>((n + frames / 2) / frames); };
    char text[512];
    std::snprintf(text, sizeof text,
                  "gxm: runs: a frame %llu draws with runs (%llu kept without, %llu left out whole), %llu triangles, "
                  "%llu facing away, %llu out of view; indices %llu of %llu, vertices only left out use %llu of %llu; "
                  "%llu runs tested, %llu ranges, test %.2f ms; %u meshes hold %llu bytes of runs",
                  a_frame(since[0]), a_frame(without), a_frame(since[2]), a_frame(since[3]), a_frame(since[4]),
                  a_frame(since[5]), a_frame(since[8]), a_frame(since[9]), a_frame(since[11]), a_frame(since[10]),
                  a_frame(since[6]), a_frame(since[7]),
                  static_cast<double>(since[12]) / 1e3 / static_cast<double>(frames), meshes_,
                  static_cast<unsigned long long>(bytes_));
    line = text;
    return true;
}

bool RunTester::test(const MeshRuns* runs, CellOrder order, uint32_t index_count, uint32_t vertex_count,
                     RunRequest& request, DrawRange* ranges) {
    const auto add = [](std::atomic<uint32_t>& to, uint64_t n) {
        to.fetch_add(static_cast<uint32_t>(n), std::memory_order_relaxed);
    };
    if (runs == nullptr || order != runs->order) {
        add(tally_.without, 1);
        return true;
    }
    // every 16th test is timed, and counted as 16: the clock costs about what a small mesh's test does
    const bool timed = tests_++ % 16 == 0;
    const auto began = timed ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point();
    uint32_t mask[kRunWords];
    RunCounts counts;
    DrawRange counted[kMaxDrawRanges];
    DrawRange* const out = mode_ == RunsMode::kCount ? counted : ranges;
    const uint32_t most = mode_ == RunsMode::kCount ? kMaxDrawRanges : request.room;
    const uint32_t count =
        test_runs(*runs, request.view, mask, counts) ? run_ranges(*runs, mask, gap_, out, most) : 0;
    if (timed) {
        const auto took = std::chrono::steady_clock::now() - began;
        add(tally_.us, 16 * static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(took).count()));
    }
    add(tally_.draws, 1);
    add(tally_.whole, count == 0);
    add(tally_.triangles, runs->triangles);
    add(tally_.facing, counts.facing_triangles);
    add(tally_.outside, counts.outside_triangles);
    add(tally_.runs, runs->count);
    add(tally_.ranges, count);
    add(tally_.indices, index_count);
    uint64_t drawn = 0;
    for (uint32_t i = 0; i < count; ++i) drawn += out[i].count;
    add(tally_.drawn_indices, drawn);
    add(tally_.vertices, vertex_count);
    if (!runs->indices.empty()) add(tally_.vertices_left, vertices_left_out(*runs, out, count, scratch_));
    if (mode_ == RunsMode::kCount) return true;
    request.count = count;
    return count != 0;
}

}  // namespace jet2::gxm
