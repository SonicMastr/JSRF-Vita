#include "run_pass.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <new>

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

RunPass::RunPass() : constants_(kConstantBytes) {}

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

namespace {

// Whether the float4 at `a` is the one at `b`: four words, not a call.
inline bool same_row(const void* a, const void* b) {
    uint32_t x[4], y[4];
    std::memcpy(x, a, sizeof x);
    std::memcpy(y, b, sizeof y);
    return ((x[0] ^ y[0]) | (x[1] ^ y[1]) | (x[2] ^ y[2]) | (x[3] ^ y[3])) == 0;
}

}  // namespace

const RunView* RunPass::view_of(const gpu::Draw& draw, const PositionForm& form) {
    const auto* const constants = static_cast<const uint8_t*>(draw.vertexConstants);
    const uint32_t bytes = constants != nullptr ? draw.vertexConstantBytes : 0;
    const uint32_t rows = static_cast<uint32_t>(form.rows.size());
    const gpu::Texture* const target = draw.colour != nullptr ? draw.colour : draw.depth;
    const uint32_t width = target != nullptr ? target->desc.width : 0;
    const uint32_t height = target != nullptr ? target->desc.height : 0;
    // the same as the draw before: its constants are read where they lie, a row past them never
    bool same = &form == made_of_.form && width == made_of_.width && height == made_of_.height &&
                std::memcmp(draw.viewport, made_of_.viewport, sizeof made_of_.viewport) == 0 &&
                std::memcmp(&draw.scissor, &made_of_.scissor, sizeof made_of_.scissor) == 0;
    for (uint32_t i = 0; same && i < rows; ++i) {
        const uint32_t offset = form.rows[i];
        same = offset + kRunRowBytes <= bytes && same_row(made_of_.rows[i], constants + offset);
    }
    if (same) return view_given_ ? &view_ : nullptr;

    for (uint32_t i = 0; i < rows; ++i) {
        const uint32_t offset = form.rows[i];
        float* const row = made_of_.rows[i];
        if (offset + kRunRowBytes <= bytes) {
            std::memcpy(row, constants + offset, kRunRowBytes);
        } else {   // past the game's constants the block is zero
            std::memset(row, 0, kRunRowBytes);
            if (offset < bytes) std::memcpy(row, constants + offset, bytes - offset);
        }
    }
    if (runs_counted(mode_)) ++sums_[kViews];
    made_of_.form = &form;
    made_of_.width = width;
    made_of_.height = height;
    std::memcpy(made_of_.viewport, draw.viewport, sizeof made_of_.viewport);
    made_of_.scissor = draw.scissor;
    view_given_ = false;
    if (!(draw.viewport[2] > 0) || !(draw.viewport[3] > 0) || width == 0 || height == 0) return nullptr;

    // what the draw can write: the scissor, widened to whole tiles (state.cpp set_scissor), within the target
    const long w = static_cast<long>(width), h = static_cast<long>(height);
    const long tile = kTilePixels;
    const long left = std::clamp<long>(draw.scissor.left, 0, w) / tile * tile;
    const long top = std::clamp<long>(draw.scissor.top, 0, h) / tile * tile;
    const long right = std::min<long>((std::clamp<long>(draw.scissor.right, 0, w) + tile - 1) / tile * tile, w);
    const long bottom = std::min<long>((std::clamp<long>(draw.scissor.bottom, 0, h) + tile - 1) / tile * tile, h);
    // two pixels more: the GPU rounds screen positions
    const PixelRect pixels{static_cast<float>(left - 2), static_cast<float>(top - 2), static_cast<float>(right + 2),
                           static_cast<float>(bottom + 2)};

    for (uint32_t i = 0; i < rows; ++i) std::memcpy(constants_.data() + form.rows[i], made_of_.rows[i], kRunRowBytes);
    ClipRows clip;
    view_given_ = clip_rows(form, constants_.data(), kConstantBytes, clip);
    if (!view_given_) return nullptr;
    view_ = run_view(clip, draw.viewport, pixels);
    return &view_;
}

void RunPass::ahead(const gpu::Draw& draw) {
    if (draw.geometry != nullptr) __builtin_prefetch(&draw.geometry->run_box);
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
    // This draw's runs, asked for while its view is made and its mesh tested: the head and the first records.
    const RunSet* const set = geometry->run_set;
    for (uint32_t line = 0; line < 3; ++line) __builtin_prefetch(reinterpret_cast<const uint8_t*>(set) + 32 * line);
    // every 16th test is timed, and counted as 16: the clock costs about what a small mesh's test does
    const bool counting = runs_counted(mode_);
    const bool timed = counting && tests_++ % 16 == 0;
    const auto began = timed ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point();

    const RunView* const view = view_of(draw, *form);
    if (view == nullptr) {
        if (counting) count_untested(*geometry, order, form);
        return;
    }
    // The whole mesh first, by the box in the geometry: only a mesh the view cuts has its runs looked at.
    const MeshTest mesh = test_mesh(box, *view);
    const MeshSide side = mesh.side;
    RunCounts counts;
    uint32_t ranges = side == MeshSide::kOut ? 0 : kDrawWhole;
    if (side == MeshSide::kCut || side == MeshSide::kCross) {
        uint32_t mask[kRunWords];
        ranges = test_runs(*set, *view, mesh, mask, counts)
                     ? run_ranges(*set, mask, gap_, list_.ranges, kMaxDrawRanges)
                     : 0;
    }
    if (timed) {
        const auto took = std::chrono::steady_clock::now() - began;
        sums_[kUs] += static_cast<uint32_t>(16 * std::chrono::duration_cast<std::chrono::microseconds>(took).count());
    }
    if (ranges != kDrawWhole && mode_ != RunsMode::kCount) {
        list_.head.count = ranges;
        info.runs = &list_.head;
    }
    if (counting) count(*geometry, side, counts, ranges);
}

void RunPass::count(const gpu::Geometry& geometry, MeshSide side, const RunCounts& counts, uint32_t ranges) {
    const jet2gxm::GeometryPlan& plan = geometry.kept->plan;
    const RunSet& runs = *geometry.run_set;
    ++sums_[kDraws];
    sums_[kLeftWhole] += side == MeshSide::kOut || ranges == 0;
    const bool cut = side == MeshSide::kCut || side == MeshSide::kCross;
    sums_[kCutMeshes] += cut;
    sums_[kTriangles] += runs.triangles;
    sums_[kOutside] += side == MeshSide::kOut ? runs.triangles : counts.outside_triangles;
    sums_[kRunsLooked] += cut ? runs.count : 0;
    sums_[kRanges] += ranges == kDrawWhole ? 1 : ranges;
    sums_[kIndices] += plan.index_count;
    uint32_t drawn = ranges == kDrawWhole ? plan.index_count : 0;
    for (uint32_t i = 0; ranges != kDrawWhole && i < ranges; ++i) drawn += list_.ranges[i].count;
    sums_[kDrawnIndices] += drawn;
    sums_[kVertices] += plan.vertex_count;
    if (mode_ == RunsMode::kCount && ranges != kDrawWhole && geometry.runs && !geometry.runs->indices.empty())
        sums_[kVerticesLeft] += vertices_left_out(*geometry.runs, list_.ranges, ranges, scratch_);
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

const RunSet* RunArena::add(const RunSet& set) {
    const uint32_t lines = lines_of(set);
    const std::lock_guard<std::mutex> lock(mutex_);
    Chunk* room = nullptr;
    size_t span = 0;
    for (Chunk& chunk : chunks_) {
        for (size_t i = 0; room == nullptr && i < chunk.free.size(); ++i)
            if (chunk.free[i].lines >= lines) room = &chunk, span = i;
        if (room != nullptr) break;
    }
    if (room == nullptr) {
        std::unique_ptr<Line[]> memory(new (std::nothrow) Line[kChunkLines]);
        if (!memory) return nullptr;
        chunks_.push_back(Chunk{std::move(memory), {Span{0, kChunkLines}}});
        room = &chunks_.back();
        span = 0;
    }
    Span& free = room->free[span];
    void* const at = room->lines.get() + free.first;
    free.first += lines;
    free.lines -= lines;
    if (free.lines == 0) room->free.erase(room->free.begin() + static_cast<std::ptrdiff_t>(span));
    std::memcpy(at, &set, set.bytes());
    bytes_.fetch_add(lines * static_cast<uint32_t>(sizeof(Line)), std::memory_order_relaxed);
    return static_cast<const RunSet*>(at);
}

void RunArena::remove(const RunSet* set) {
    if (set == nullptr) return;
    const uint32_t lines = lines_of(*set);
    const std::lock_guard<std::mutex> lock(mutex_);
    const auto* const at = reinterpret_cast<const Line*>(set);
    for (Chunk& chunk : chunks_) {
        const Line* const first = chunk.lines.get();
        if (std::less<const Line*>()(at, first) || !std::less<const Line*>()(at, first + kChunkLines)) continue;
        const Span gone{static_cast<uint32_t>(at - first), lines};
        std::vector<Span>& free = chunk.free;
        size_t i = 0;
        while (i < free.size() && free[i].first < gone.first) ++i;
        free.insert(free.begin() + static_cast<std::ptrdiff_t>(i), gone);
        // joined with the free spans next to it
        if (i + 1 < free.size() && free[i].first + free[i].lines == free[i + 1].first) {
            free[i].lines += free[i + 1].lines;
            free.erase(free.begin() + static_cast<std::ptrdiff_t>(i) + 1);
        }
        if (i != 0 && free[i - 1].first + free[i - 1].lines == free[i].first) {
            free[i - 1].lines += free[i].lines;
            free.erase(free.begin() + static_cast<std::ptrdiff_t>(i));
        }
        bytes_.fetch_sub(lines * static_cast<uint32_t>(sizeof(Line)), std::memory_order_relaxed);
        return;
    }
}

void RunPass::keep(gpu::Geometry& geometry) {
    if (!geometry.runs) return;
    geometry.run_set = arena_.add(geometry.runs->set());
    if (geometry.run_set == nullptr) {
        geometry.run_box = RunBox{};
    } else {
        meshes_.fetch_add(1, std::memory_order_relaxed);
    }
    if (mode_ == RunsMode::kCount && geometry.run_set != nullptr)
        std::vector<uint32_t>().swap(geometry.runs->words);   // the arena's now
    else
        geometry.runs.reset();
}

void RunPass::drop(gpu::Geometry& geometry) {
    if (geometry.run_set == nullptr) return;
    arena_.remove(geometry.run_set);
    geometry.run_set = nullptr;
    geometry.run_box = RunBox{};
    meshes_.fetch_sub(1, std::memory_order_relaxed);
}

bool RunPass::report(uint64_t frames, std::string& line) {
    if (mode_ == RunsMode::kOff || frames == 0) return false;
    if (!runs_counted(mode_)) {
        const uint32_t meshes = meshes_.load(std::memory_order_relaxed);
        if (meshes == 0) return false;
        line = "gxm: runs: " + std::to_string(meshes) + " meshes hold " +
               std::to_string(arena_.bytes()) +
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
    uint32_t since[kSums];
    for (int i = 0; i < kSums; ++i) {
        since[i] = sums_[i] - last_[i];
        last_[i] = sums_[i];
    }
    uint32_t without[kUntested], vertices[kUntested], all = 0;
    for (int i = 0; i < kUntested; ++i) {
        without[i] = untested_[i] - last_untested_[i];
        vertices[i] = untested_vertices_[i] - last_untested_vertices_[i];
        last_untested_[i] = untested_[i];
        last_untested_vertices_[i] = untested_vertices_[i];
    }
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
                  static_cast<unsigned long long>(arena_.bytes()));
    line = text;
    return true;
}

}  // namespace jet2::gxm
