#include "gxm/m17/pass_plan.h"

#include <algorithm>
#include <cmath>

#include "pass_clear.h"

namespace rhi::gxm::m17 {
namespace {

// What the planner works out about a pass before it knows which surfaces were stored.
struct PassInfo {
    PassPlan plan;
    bool needs_history = false;   // depth or stencil work that does not begin by clearing both planes
};

// One recorded Clear command and where it sits among the draws.
struct ClearRef {
    int32_t command = 0;          // index in frame.clears()
    uint32_t draws_before = 0;    // draws recorded before it, frame-wide
};

// The commands of one pass, found by a single scan of the frame (rhi.h: the i-th command of a kind uses the i-th record).
struct PassScan {
    size_t index = 0;
    Target target;
    ClearOp begin;
    uint32_t first_draw = 0, draw_count = 0;
    std::vector<ClearRef> clears;
};

// Two passes share a depth surface when they share the depth texture, the back buffer, or a scratch of one size.
bool same_depth_surface(const SurfaceKey& a, const SurfaceKey& b) {
    if (a.scratch != b.scratch) return false;
    if (a.scratch) return a.w == b.w && a.h == b.h;
    return a.depth == b.depth;
}

SurfaceKey resolve_surface(const Target& target, const SurfaceHistory& history) {
    SurfaceKey key;
    if (target.color == 0) return key;   // the back buffer: 640x480 with its own depth surface
    key.color = target.color;
    key.depth = target.depth;
    history.size_of(target.color, key.w, key.h);
    // A color target with no depth texture draws on the scratch surface of its size (M17-D4a, texture_store.cpp:187-209).
    key.scratch = target.depth == 0;
    return key;
}

ClearDraw make_clear_draw(const SurfaceKey& surface, const ClearOp& op, int32_t command, uint32_t before_draw,
                          bool fold_depth_stencil) {
    ClearDraw draw;
    draw.clear_command = command;
    draw.before_draw = before_draw;
    draw.color = op.color;
    for (int lane = 0; lane < 4; ++lane) draw.rgba[lane] = to_byte(op.rgba[lane]);
    // Depth and stencil that became the surface's background are not drawn.
    draw.depth = op.depth && !fold_depth_stencil;
    draw.stencil = op.stencil && !fold_depth_stencil;
    draw.z = op.z;
    draw.stencil_ref = op.s;
    draw.viewport = rhi::Viewport{0, 0, float(surface.w), float(surface.h), 0, 1};
    draw.region_clip = RegionClip{true, 0, 0, uint16_t(surface.w ? surface.w - 1 : 0),
                                  uint16_t(surface.h ? surface.h - 1 : 0)};
    return draw;
}

}  // namespace

bool operator==(const SurfaceKey& a, const SurfaceKey& b) {
    return a.color == b.color && a.depth == b.depth && a.w == b.w && a.h == b.h && a.scratch == b.scratch;
}

uint8_t to_byte(float value) {
    if (!(value > 0.0f)) return 0;   // also NaN
    if (value >= 1.0f) return 255;
    return uint8_t(std::floor(double(value) * 255.0 + 0.5));
}

void SurfaceHistory::create_texture(TextureId id, uint32_t width, uint32_t height) {
    sizes_[id] = {uint16_t(std::min<uint32_t>(width, 0xFFFF)), uint16_t(std::min<uint32_t>(height, 0xFFFF))};
}

void SurfaceHistory::destroy_texture(TextureId id) {
    sizes_.erase(id);
    color_written_.erase(id);
    SurfaceKey as_depth;
    as_depth.depth = id;
    as_depth.scratch = false;
    depth_written_.erase(depth_key(as_depth));
    depth_stored_.erase(depth_key(as_depth));
}

void SurfaceHistory::size_of(TextureId id, uint16_t& width, uint16_t& height) const {
    const auto it = sizes_.find(id);
    width = it == sizes_.end() ? 0 : it->second.first;
    height = it == sizes_.end() ? 0 : it->second.second;
}

bool& SurfaceHistory::depth_written(const SurfaceKey& surface) { return depth_written_[depth_key(surface)]; }

bool SurfaceHistory::depth_stored(const SurfaceKey& surface) const {
    return !surface.scratch && depth_stored_.count(depth_key(surface)) != 0;
}

void SurfaceHistory::set_depth_stored(const SurfaceKey& surface) {
    if (!surface.scratch) depth_stored_.insert(depth_key(surface));
}

// Back buffer: 0. A depth texture: its id above bit 40. A scratch surface: its size above bit 41.
uint64_t SurfaceHistory::depth_key(const SurfaceKey& surface) {
    if (surface.scratch) return (2ull << 40) | (uint64_t(surface.w) << 16) | surface.h;
    if (surface.depth != 0) return (1ull << 40) | surface.depth;
    return 0;
}

std::vector<PassPlan> plan_passes(const FrameList& frame, SurfaceHistory& history) {
    // Scan: texture commands update the history as they come (a pass may target a texture this frame creates); the
    // passes are collected with their draws and Clear commands.
    std::vector<PassScan> scans;
    std::vector<TextureId> destroyed;
    size_t pass = 0, clear = 0, draw = 0, create = 0, destroy = 0;
    for (const Command command : frame.commands()) {
        switch (command) {
        case Command::CreateTexture: {
            const TextureCreate& made = frame.texture_creates()[create++];
            history.create_texture(made.id, made.desc.width, made.desc.height);
            break;
        }
        case Command::DestroyTexture:
            destroyed.push_back(frame.texture_destroys()[destroy++]);
            break;
        case Command::BeginPass: {
            PassScan scan;
            scan.index = pass;
            scan.target = frame.pass_target(pass);
            scan.begin = frame.pass_clear(pass);
            scan.first_draw = uint32_t(draw);
            scans.push_back(scan);
            ++pass;
            break;
        }
        case Command::Clear:
            scans.back().clears.push_back(ClearRef{int32_t(clear++), uint32_t(draw)});
            break;
        case Command::Draw:
            ++draw;
            ++scans.back().draw_count;
            break;
        case Command::BeginFrame:
        case Command::EndPass:
        case Command::UpdateTexture:
        case Command::Present:
            break;
        }
    }

    // First sweep, in order: the written flags, the clears, and which passes need history. None of it depends on what
    // was stored.
    std::vector<PassInfo> infos;
    infos.reserve(scans.size());
    {
        for (const PassScan& scan : scans) {
            PassInfo info;
            PassPlan& plan = info.plan;
            plan.pass_index = scan.index;
            plan.first_draw = scan.first_draw;
            plan.draw_count = scan.draw_count;
            plan.surface = resolve_surface(scan.target, history);

            // Depth or stencil work: a draw that tests or writes either plane, or a clear of either (the original
            // clears, not the first-use widening below).
            bool work = scan.begin.depth || scan.begin.stencil;
            for (const ClearRef& ref : scan.clears) {
                const ClearOp& op = frame.clears()[size_t(ref.command)];
                work = work || op.depth || op.stencil;
            }
            for (uint32_t i = 0; i < scan.draw_count; ++i) {
                const PipelineState& state = frame.draws()[scan.first_draw + i].pipeline;
                work = work || state.depth_enable || state.stencil.enable;
            }
            plan.depth_work = work;

            // First use: what the pass would keep of an undefined attachment is cleared instead.
            bool& color_written = history.color_written(plan.surface.color);
            bool& depth_written = history.depth_written(plan.surface);
            plan.color_first_use_black = !color_written && !scan.begin.color;
            const ClearOp begin = rhi::detail::first_use_clear(scan.begin, color_written, depth_written);

            // The leading clears are the pass begin's and the Clear commands before the first draw. When together they
            // clear both planes, the surface starts at those values and nothing is loaded.
            bool lead_depth = begin.depth, lead_stencil = begin.stencil;
            float z = begin.z;
            uint8_t s = begin.s;
            for (const ClearRef& ref : scan.clears) {
                if (ref.draws_before != scan.first_draw) continue;
                const ClearOp& op = frame.clears()[size_t(ref.command)];
                if (op.depth) {
                    lead_depth = true;
                    z = op.z;
                }
                if (op.stencil) {
                    lead_stencil = true;
                    s = op.s;
                }
            }
            const bool fold = lead_depth && lead_stencil;
            if (fold) {
                plan.background_depth = z;
                plan.background_stencil = s;
            }
            info.needs_history = work && !fold;

            // Clears that are geometry, in command order.
            const auto push = [&](const ClearDraw& clear_draw) {
                if (clear_draw.color || clear_draw.depth || clear_draw.stencil) plan.clear_draws.push_back(clear_draw);
            };
            push(make_clear_draw(plan.surface, begin, -1, scan.first_draw, fold));
            for (const ClearRef& ref : scan.clears) {
                const bool leading = ref.draws_before == scan.first_draw;
                push(make_clear_draw(plan.surface, frame.clears()[size_t(ref.command)], ref.command, ref.draws_before,
                                     fold && leading));
            }
            infos.push_back(std::move(info));
        }
    }

    // Second sweep, in order: load and store, from what earlier scenes stored and what later scenes need. A scratch
    // surface has no history (see the header).
    for (size_t k = 0; k < infos.size(); ++k) {
        PassPlan& plan = infos[k].plan;
        if (plan.surface.scratch) continue;
        plan.load_depth_stencil = infos[k].needs_history && history.depth_stored(plan.surface);
        if (!plan.depth_work) continue;
        bool later_needs_history = false, later_work = false;
        for (size_t j = k + 1; j < infos.size(); ++j) {
            if (!same_depth_surface(plan.surface, infos[j].plan.surface)) continue;
            later_needs_history = later_needs_history || infos[j].needs_history;
            later_work = later_work || infos[j].plan.depth_work;
        }
        // A scene stores when a later scene needs history; the last scene with depth work stores so the next frame can
        // load it.
        plan.store_depth_stencil = later_needs_history || !later_work;
        if (plan.store_depth_stencil) history.set_depth_stored(plan.surface);
    }

    for (const TextureId id : destroyed) history.destroy_texture(id);

    std::vector<PassPlan> plans;
    plans.reserve(infos.size());
    for (PassInfo& info : infos) plans.push_back(std::move(info.plan));
    return plans;
}

BoundState clear_raster_state(const ClearDraw& clear) {
    BoundState state;
    state.depth = DepthBound{DepthFunc::Always, clear.depth};
    if (clear.stencil) {
        state.stencil.func = DepthFunc::Always;
        state.stencil.ref = clear.stencil_ref;
        state.stencil.read_mask = 0xFF;
        state.stencil.write_mask = 0xFF;
        state.stencil.pass = StencilOp::Replace;
    }
    state.cull = CullMode::None;
    state.polygon = PolygonMode::TriangleFill;
    state.fragment_enabled = clear.color;
    state.viewport = clear.viewport;
    state.region_clip = clear.region_clip;
    return state;
}

}  // namespace rhi::gxm::m17
