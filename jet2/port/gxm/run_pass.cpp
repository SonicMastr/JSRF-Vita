#include "run_pass.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "objects.h"
#include "position_form.h"
#include "state.h"

namespace jet2::gxm {

RunsMode runs_mode_named(const char* value) {
    return value != nullptr && std::strcmp(value, "count") == 0 ? RunsMode::kCount : RunsMode::kOff;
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
    return "gxm: runs of " + std::to_string(run_triangles_) +
           " triangles of kept meshes are tested and counted; the draws are unchanged (JET2_GXM_RUNS=count)";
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

bool draw_ranges(const gpu::Draw& draw, uint32_t gap, DrawRange* ranges, uint32_t& count, RunCounts& counts) {
    const gpu::Geometry* const geometry = draw.geometry;
    const gpu::Shader* const vertex = draw.vertexShader;
    if (geometry == nullptr || !geometry->runs || vertex == nullptr || !vertex->position) return false;
    const MeshRuns& runs = *geometry->runs;
    const uint8_t topology = draw.state.topology;
    const CellOrder order = topology == gpu::TOPOLOGY_TRIANGLES        ? CellOrder::kList
                            : topology == gpu::TOPOLOGY_TRIANGLE_STRIP ? CellOrder::kStrip
                                                                       : CellOrder::kNone;
    if (order != runs.order || draw.state.wireframe) return false;
    // what the draw can write: the scissor, widened to whole tiles (state.cpp set_scissor), within the target
    const gpu::Texture* const target = draw.colour != nullptr ? draw.colour : draw.depth;
    if (target == nullptr || !(draw.viewport[2] > 0) || !(draw.viewport[3] > 0)) return false;
    const long width = static_cast<long>(target->desc.width), height = static_cast<long>(target->desc.height);
    const long left = std::clamp<long>(draw.scissor.left, 0, width) / kTilePixels * kTilePixels;
    const long top = std::clamp<long>(draw.scissor.top, 0, height) / kTilePixels * kTilePixels;
    const long right = std::min<long>(
        (std::clamp<long>(draw.scissor.right, 0, width) + kTilePixels - 1) / kTilePixels * kTilePixels, width);
    const long bottom = std::min<long>(
        (std::clamp<long>(draw.scissor.bottom, 0, height) + kTilePixels - 1) / kTilePixels * kTilePixels, height);
    // two pixels more: the GPU rounds screen positions
    const PixelRect pixels{static_cast<float>(left - 2), static_cast<float>(top - 2), static_cast<float>(right + 2),
                           static_cast<float>(bottom + 2)};
    ClipRows clip;
    if (!clip_rows(*vertex->position, draw.vertexConstants,
                   draw.vertexConstants != nullptr ? draw.vertexConstantBytes : 0, clip))
        return false;
    const RunView view = run_view(clip, draw.viewport, pixels, draw.state.cull);
    uint32_t mask[kRunWords];
    count = test_runs(runs, view, mask, counts) ? run_ranges(runs, mask, gap, ranges) : 0;
    return true;
}

void RunPass::count(const gpu::Draw& draw, uint64_t (*now_ns)()) {
    if (draw.geometry == nullptr) return;
    DrawRange ranges[kMaxDrawRanges];
    uint32_t count = 0;
    RunCounts counts;
    const uint64_t began = now_ns();
    const bool tested = draw_ranges(draw, gap_, ranges, count, counts);
    totals_.ns += now_ns() - began;
    if (!tested) {
        ++totals_.without;
        return;
    }
    const MeshRuns& runs = *draw.geometry->runs;
    ++totals_.draws;
    totals_.whole += count == 0;
    totals_.triangles += runs.triangles;
    totals_.facing += counts.facing_triangles;
    totals_.outside += counts.outside_triangles;
    totals_.runs += runs.count;
    totals_.ranges += count;
    totals_.indices += draw.indexCount;
    for (uint32_t i = 0; i < count; ++i) totals_.drawn_indices += ranges[i].count;
    totals_.vertices += draw.vertexCount;
    if (!runs.indices.empty()) totals_.vertices_left += vertices_left_out(runs, ranges, count, scratch_);
}

void RunPass::held(const MeshRuns& runs, bool added) {
    meshes_ = added ? meshes_ + 1 : meshes_ - 1;
    bytes_ = added ? bytes_ + runs.bytes() : bytes_ - runs.bytes();
}

bool RunPass::report(uint64_t frames, std::string& line) {
    if (mode_ == RunsMode::kOff || frames == 0 || (totals_.draws == 0 && meshes_ == 0)) return false;
    const Totals& t = totals_;
    const auto a_frame = [frames](uint64_t n) { return static_cast<unsigned long long>((n + frames / 2) / frames); };
    char text[512];
    std::snprintf(text, sizeof text,
                  "gxm: runs: a frame %llu draws with runs (%llu kept without, %llu left out whole), %llu triangles, "
                  "%llu facing away, %llu out of view; indices %llu of %llu, vertices only left out use %llu of %llu; "
                  "%llu runs tested, %llu ranges, test %.2f ms; %u meshes hold %llu bytes of runs",
                  a_frame(t.draws), a_frame(t.without), a_frame(t.whole), a_frame(t.triangles), a_frame(t.facing),
                  a_frame(t.outside), a_frame(t.drawn_indices), a_frame(t.indices), a_frame(t.vertices_left),
                  a_frame(t.vertices), a_frame(t.runs), a_frame(t.ranges),
                  static_cast<double>(t.ns) / 1e6 / static_cast<double>(frames), meshes_,
                  static_cast<unsigned long long>(bytes_));
    line = text;
    totals_ = Totals();
    return true;
}

}  // namespace jet2::gxm
