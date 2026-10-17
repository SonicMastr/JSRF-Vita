#pragma once
// Scenes, targets and clears on the device (spec M17-D2, D4, D4a, D5; plan Task 29). Vita only.
//
// This file turns what the portable planner decided (pass_plan.h: a PassPlan per BeginPass, with its ClearDraws) into
// libgxm calls, and nothing more: every decision is the planner's. Task 31's renderer calls, per frame:
//
//     scenes.begin_frame();
//     for each pass:  scenes.begin_scene(plan, err);
//                       ... draw_clear() for each plan.clear_draws entry at its before_draw index,
//                       ... Task 30's draws ...
//                     scenes.end_scene(err);
//
// Scenes. begin_scene() resolves the pass's surfaces (the back buffer, or an RHI target's colour and depth, or the scratch
// depth of the target's size), sets the depth surface's background, force-load and force-store from the plan, and calls
// sceGxmBeginScene with a store surface that has depth and stencil whenever the surface has any (context.h:1663-1675: a
// scene that tests depth or stencil needs one, and this one is always passed so that it never has to be guessed).
// end_scene() ends the scene with the fragment notification {serials.word, serials.next} and then submitted = next++
// (M17-D2, D5). There is no vertex notification: nothing waits on vertex completion in M17.
//
// First use. The planner has applied rhi::detail::first_use_clear already: a pass on a surface that was never written
// carries its black colour clear (the first of plan.clear_draws) and the depth 1 / stencil 0 background (pass_plan.h).
// The device keeps its own written and stored flags (Device::back_written, DepthSurface::written / stored, ColorTarget::
// written), set by begin_scene, and checks the plan against them: a first-use pass without those clears, or a force-load
// of a surface no scene stored, is a planner/device disagreement and fails begin_scene naming the pass, rather than
// drawing from CDRAM that holds nothing defined (M17-D4a: "no frame ever loads depth that was not stored").
//
// Waiting. Nothing here waits for the GPU. Only the allocations that TargetSurfaces makes can, and they wait for
// Device::serials.submitted (render_targets_vita.h).
//
// Clears. A clear that is not a leading clear of both planes is geometry (M17-D4a): one oversized triangle, FILL, cull off.
// draw_clear() draws it and then marks every binding it touched unknown in the state shadow, so that the next draw
// re-emits them (state_shadow.h clear_touched_fields).
#include <psp2/gxm.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "gxm/m17/pass_plan.h"
#include "gxm/m17/state_shadow.h"
#include "gxm/m17/statistics.h"
#include "gxm/m17/vita/device.h"
#include "gxm/m17/vita/render_targets_vita.h"
#include "gxm/m17/vita/target_sizes.h"

namespace rhi::gxm::m17::vita {

// The clear programs (bank entries ClearVertex and ClearFragment, shaders/clear.vert.cg and clear.frag.cg), as Task 30's
// program cache made them: the fragment program is the no-blend one that writes all four channels.
struct ClearPrograms {
    const SceGxmVertexProgram* vertex = nullptr;
    const SceGxmFragmentProgram* fragment = nullptr;
};

// One vertex of the clear triangle, as clear.vert.cg reads it: ATTR0 the clip-space position (float4) and ATTR1 the colour
// (float4), interleaved in vertex stream 0. Task 30's ClearVertex program declares exactly this layout.
struct ClearVertex {
    float position[4];
    float colour[4];
};
static_assert(sizeof(ClearVertex) == 32, "the clear vertex program's stream stride");
constexpr uint32_t kClearVertexCount = 3;
constexpr uint32_t kClearVertexBytes = kClearVertexCount * sizeof(ClearVertex);
constexpr uint32_t kClearVertexAlign = 16;   // a vertex stream is read from a 16-byte aligned address

// Where the clear's three vertices go: the current frame slot (M17-D5). The renderer implements it on its SlotRing, with
// the waits that implies. The memory must be GPU-visible, written before sceGxmDraw returns, and stay untouched until
// the frame's last scene has ended. Returns nullptr and sets `err` when the slot has no room.
class ClearVertexSlot {
public:
    virtual ~ClearVertexSlot() = default;
    virtual void* reserve(size_t bytes, size_t align, std::string& err) = 0;
};

// The raster fields of `state` named in `fields` as libgxm calls: depth, stencil, cull, polygon mode, fragment enable,
// viewport and region clip. Programs, streams, buffers and textures are not touched. The viewport is the draw's own
// (x + w/2, w/2, y + h/2, -h/2, (max_z + min_z)/2, (max_z - min_z)/2: programs emit GL clip z and unnegated clip y,
// M17-D4). `clear_viewport` selects the clear mapping instead (z offset 0, z scale 1: the stored depth is the vertex z).
void emit_raster_fields(SceGxmContext* context, const BoundState& state, Field fields, bool clear_viewport);

class SceneRunner {
public:
    // `stats` receives the scenes-per-frame overflows ("GXM targets: scenes-per-frame overflows", M17-D22).
    SceneRunner(Device& device, TargetSurfaces& targets, StateShadow& shadow, BackendStats& stats,
                LogFn log = log_to_stderr);

    // A frame starts: the per-size scene counts restart (M17-D3).
    void begin_frame();

    // Begins the scene of `plan`. Fails with a message naming the pass when the planner and the device disagree about
    // history (a load of depth no scene stored, a first use with nothing to clear it) or when libgxm refuses. A scene
    // begun beyond its size's scenesPerFrame is counted, logged once for that size, and still begun: libgxm would only
    // make the CPU wait in sceGxmBeginScene (M17-D3).
    bool begin_scene(const PassPlan& plan, std::string& err);
    // Draws one clear of the open scene. `clear` is a plan.clear_draws entry.
    bool draw_clear(const ClearDraw& clear, const ClearPrograms& programs, ClearVertexSlot& slot, std::string& err);
    // Ends the open scene: the fragment notification {serials.word, serials.next}, then submitted = next++.
    bool end_scene(std::string& err);

    bool in_scene() const { return in_scene_; }
    // The serial the next scene to end carries: the open scene's while one is open (Device::serials.next).
    uint32_t open_scene_serial() const { return device_.serials.next; }

private:
    struct Surfaces;
    bool resolve(const PassPlan& plan, Surfaces& out, std::string& err);

    Device& device_;
    TargetSurfaces& targets_;
    StateShadow& shadow_;
    BackendStats& stats_;
    LogFn log_;
    bool in_scene_ = false;
    std::vector<bool> overflow_logged_;   // by size index
};

}  // namespace rhi::gxm::m17::vita
