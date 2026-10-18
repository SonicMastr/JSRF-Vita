#include "gxm/m17/vita/scene_vita.h"

#include <cstdio>

namespace rhi::gxm::m17::vita {

// plan_types.h's enums carry the SDK's numeric values so that this translation unit can pass them to libgxm after a
// cast (plan_types.h header comment). The casts below are only sound while these hold.
static_assert(uint32_t(DepthFunc::Never) == SCE_GXM_DEPTH_FUNC_NEVER && uint32_t(DepthFunc::Less) == SCE_GXM_DEPTH_FUNC_LESS &&
                  uint32_t(DepthFunc::Equal) == SCE_GXM_DEPTH_FUNC_EQUAL &&
                  uint32_t(DepthFunc::LessEqual) == SCE_GXM_DEPTH_FUNC_LESS_EQUAL &&
                  uint32_t(DepthFunc::Greater) == SCE_GXM_DEPTH_FUNC_GREATER &&
                  uint32_t(DepthFunc::NotEqual) == SCE_GXM_DEPTH_FUNC_NOT_EQUAL &&
                  uint32_t(DepthFunc::GreaterEqual) == SCE_GXM_DEPTH_FUNC_GREATER_EQUAL &&
                  uint32_t(DepthFunc::Always) == SCE_GXM_DEPTH_FUNC_ALWAYS,
              "DepthFunc is SceGxmDepthFunc");
static_assert(uint32_t(StencilOp::Keep) == SCE_GXM_STENCIL_OP_KEEP && uint32_t(StencilOp::Zero) == SCE_GXM_STENCIL_OP_ZERO &&
                  uint32_t(StencilOp::Replace) == SCE_GXM_STENCIL_OP_REPLACE &&
                  uint32_t(StencilOp::Increment) == SCE_GXM_STENCIL_OP_INCR &&
                  uint32_t(StencilOp::Decrement) == SCE_GXM_STENCIL_OP_DECR &&
                  uint32_t(StencilOp::Invert) == SCE_GXM_STENCIL_OP_INVERT &&
                  uint32_t(StencilOp::IncrementWrap) == SCE_GXM_STENCIL_OP_INCR_WRAP &&
                  uint32_t(StencilOp::DecrementWrap) == SCE_GXM_STENCIL_OP_DECR_WRAP,
              "StencilOp is SceGxmStencilOp");
static_assert(uint32_t(CullMode::None) == SCE_GXM_CULL_NONE && uint32_t(CullMode::Clockwise) == SCE_GXM_CULL_CW &&
                  uint32_t(CullMode::CounterClockwise) == SCE_GXM_CULL_CCW,
              "CullMode is SceGxmCullMode");
static_assert(uint32_t(PolygonMode::TriangleFill) == SCE_GXM_POLYGON_MODE_TRIANGLE_FILL &&
                  uint32_t(PolygonMode::Line) == SCE_GXM_POLYGON_MODE_LINE &&
                  uint32_t(PolygonMode::Point) == SCE_GXM_POLYGON_MODE_POINT,
              "PolygonMode is SceGxmPolygonMode");
static_assert(uint32_t(GxmPrimitive::Triangles) == SCE_GXM_PRIMITIVE_TRIANGLES, "GxmPrimitive is SceGxmPrimitiveType");

namespace {

std::string code_text(int status) {
    char text[16];
    std::snprintf(text, sizeof text, "0x%08X", unsigned(status));
    return text;
}

SceGxmDepthFunc to_sdk(DepthFunc func) { return SceGxmDepthFunc(uint32_t(func)); }
SceGxmStencilOp to_sdk(StencilOp op) { return SceGxmStencilOp(uint32_t(op)); }

// The stencil compare uses the depth compare names (state_shadow.h), but SceGxmStencilFunc has values of its own
// (gxm.h: NEVER 0, LESS 0x02000000, ... ALWAYS 0x0E000000).
SceGxmStencilFunc to_sdk_stencil_func(DepthFunc func) {
    switch (func) {
    case DepthFunc::Never: return SCE_GXM_STENCIL_FUNC_NEVER;
    case DepthFunc::Less: return SCE_GXM_STENCIL_FUNC_LESS;
    case DepthFunc::Equal: return SCE_GXM_STENCIL_FUNC_EQUAL;
    case DepthFunc::LessEqual: return SCE_GXM_STENCIL_FUNC_LESS_EQUAL;
    case DepthFunc::Greater: return SCE_GXM_STENCIL_FUNC_GREATER;
    case DepthFunc::NotEqual: return SCE_GXM_STENCIL_FUNC_NOT_EQUAL;
    case DepthFunc::GreaterEqual: return SCE_GXM_STENCIL_FUNC_GREATER_EQUAL;
    case DepthFunc::Always: break;
    }
    return SCE_GXM_STENCIL_FUNC_ALWAYS;
}

// The first-use rule of the planner (pass_plan.h): a surface that no scene has written yet is cleared by its first pass,
// so the pass's plan must carry that clear. The colour clear is the pass begin's, the first of plan.clear_draws.
bool has_leading_color_clear(const PassPlan& plan) {
    for (const ClearDraw& clear : plan.clear_draws)
        if (clear.clear_command == -1 && clear.color) return true;
    return false;
}

}  // namespace

void emit_raster_fields(SceGxmContext* context, const BoundState& state, Field fields, bool clear_viewport) {
    // libgxm keeps two-sided rendering off unless asked, so the front state applies to every winding (context.h:
    // sceGxmSetTwoSidedEnable). The renderer never turns it on.
    if (any(fields & Field::Depth)) {
        sceGxmSetFrontDepthFunc(context, to_sdk(state.depth.func));
        sceGxmSetFrontDepthWriteEnable(context, state.depth.write ? SCE_GXM_DEPTH_WRITE_ENABLED : SCE_GXM_DEPTH_WRITE_DISABLED);
    }
    if (any(fields & Field::Stencil)) {
        const StencilBound& stencil = state.stencil;
        sceGxmSetFrontStencilFunc(context, to_sdk_stencil_func(stencil.func), to_sdk(stencil.fail), to_sdk(stencil.depth_fail),
                                  to_sdk(stencil.pass), stencil.read_mask, stencil.write_mask);
        sceGxmSetFrontStencilRef(context, stencil.ref);
    }
    if (any(fields & Field::Cull)) sceGxmSetCullMode(context, SceGxmCullMode(uint32_t(state.cull)));
    if (any(fields & Field::PolygonMode)) sceGxmSetFrontPolygonMode(context, SceGxmPolygonMode(uint32_t(state.polygon)));
    if (any(fields & Field::FragmentEnable))
        sceGxmSetFrontFragmentProgramEnable(context, state.fragment_enabled ? SCE_GXM_FRAGMENT_PROGRAM_ENABLED
                                                                              : SCE_GXM_FRAGMENT_PROGRAM_DISABLED);
    if (any(fields & Field::Viewport)) {
        const rhi::Viewport& v = state.viewport;
        // sceGxmSetViewport: screen = offset + scale * clip / W (context.h). The vertex programs emit unnegated clip y and
        // GL clip z (2z - w), so y scales negatively (D3D row 0 is the top) and z maps [-1, 1] to [min_z, max_z] (M17-D4).
        // A clear is drawn at z offset 0 and scale 1 with the vertex z = op.z and w = 1, so the stored depth is op.z
        // exactly (M17-D4a).
        const float z_offset = clear_viewport ? 0.0f : (v.max_z + v.min_z) * 0.5f;
        const float z_scale = clear_viewport ? 1.0f : (v.max_z - v.min_z) * 0.5f;
        sceGxmSetViewport(context, v.x + v.width * 0.5f, v.width * 0.5f, v.y + v.height * 0.5f, -v.height * 0.5f, z_offset,
                          z_scale);
    }
    if (any(fields & Field::RegionClip)) {
        // OUTSIDE clips everything outside the rectangle (Sony's own sceGxmSetDefaultRegionClipAndViewport is
        // sceGxmSetRegionClip(OUTSIDE, 0, 0, xMax, yMax), context.h); NONE turns region clip off.
        const RegionClip& clip = state.region_clip;
        sceGxmSetRegionClip(context, clip.enabled ? SCE_GXM_REGION_CLIP_OUTSIDE : SCE_GXM_REGION_CLIP_NONE, clip.x_min, clip.y_min,
                            clip.x_max, clip.y_max);
    }
}

// What begin_scene resolved: the render target of the pass's size and the surfaces to hand to sceGxmBeginScene.
struct SceneRunner::Surfaces {
    size_t size_index = 0;
    const SceGxmColorSurface* color = nullptr;
    bool* color_written = nullptr;
    DepthSurface* depth = nullptr;
};

SceneRunner::SceneRunner(Device& device, TargetSurfaces& targets, StateShadow& shadow, BackendStats& stats, LogFn log)
    : device_(device), targets_(targets), shadow_(shadow), stats_(stats), log_(std::move(log)) {}

void SceneRunner::begin_frame() { reset_scene_counts(device_); }

bool SceneRunner::resolve(const PassPlan& plan, Surfaces& out, std::string& err) {
    const std::string pass = "pass " + std::to_string(plan.pass_index);
    const SurfaceKey& key = plan.surface;
    int size_index = -1;
    if (key.color == 0) {
        // The back buffer: 640x480 colour with its own depth/stencil surface (spec M17-D3).
        size_index = find_target_size(device_, kBackBufferWidth, kBackBufferHeight);
        out.color = &device_.back_surface;
        out.color_written = &device_.back_written;
        out.depth = &device_.back_depth;
    } else {
        ColorTarget* color = targets_.color(key.color);
        if (color == nullptr) {
            err = pass + ": colour target " + std::to_string(key.color) + " does not exist";
            return false;
        }
        size_index = find_target_size(device_, color->width, color->height);
        out.color = &color->surface;
        out.color_written = &color->written;
        if (key.scratch) {
            // A colour target without a depth texture draws on the scratch surface of its size (spec M17-D4a).
            if (size_index >= 0) out.depth = targets_.scratch_depth(size_t(size_index), err);
            if (size_index >= 0 && out.depth == nullptr) {
                err = pass + ": " + err;
                return false;
            }
        } else {
            DepthTarget* depth = targets_.depth(key.depth);
            if (depth == nullptr) {
                err = pass + ": depth target " + std::to_string(key.depth) + " does not exist";
                return false;
            }
            out.depth = &depth->depth;
        }
    }
    if (size_index < 0) {
        err = pass + ": no render target of size " + std::to_string(key.w) + "x" + std::to_string(key.h) +
              " (create_target_size creates one)";
        return false;
    }
    out.size_index = size_t(size_index);
    return true;
}

bool SceneRunner::begin_scene(const PassPlan& plan, std::string& err) {
    const std::string pass = "pass " + std::to_string(plan.pass_index);
    if (in_scene_) {
        err = pass + ": a scene is already open (end_scene first)";
        return false;
    }
    Surfaces surfaces;
    if (!resolve(plan, surfaces, err)) return false;
    DepthSurface& depth = *surfaces.depth;
    const bool scratch = plan.surface.scratch;

    // The planner and the device must agree about history (pass_plan.h). These cannot happen with a correct planner, and
    // each would draw from memory that holds nothing defined (CDRAM contents are never relied on, M17-D4a), so they fail
    // loudly instead of showing garbage.
    if (!*surfaces.color_written && !has_leading_color_clear(plan)) {
        err = pass + ": the colour surface has never been written and the plan has no leading colour clear (first use)";
        return false;
    }
    if (!depth.written && !(plan.background_depth && plan.background_stencil)) {
        err = pass + ": the depth/stencil surface has never been written and the plan has no leading clear of both planes (first use)";
        return false;
    }
    if (plan.load_depth_stencil && !depth.stored) {
        err = pass + ": depth/stencil force-load requested but no scene stored the surface";
        return false;
    }

    // Everything about the depth surface is set again for every scene: the structure persists between scenes, and the
    // background, load and store of the last one must not leak into this one. A scratch surface is never loaded or
    // stored (spec M17-D4a). With no leading clear of both planes the background is the default, depth 1 and stencil 0.
    const bool store = plan.store_depth_stencil && !scratch;
    SceGxmDepthStencilSurface& surface = depth.surface;
    sceGxmDepthStencilSurfaceSetBackgroundDepth(&surface, plan.background_depth.value_or(1.0f));
    sceGxmDepthStencilSurfaceSetBackgroundStencil(&surface, plan.background_stencil.value_or(uint8_t(0)));
    sceGxmDepthStencilSurfaceSetForceLoadMode(
        &surface, plan.load_depth_stencil ? SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_ENABLED : SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_DISABLED);
    sceGxmDepthStencilSurfaceSetForceStoreMode(
        &surface, store ? SCE_GXM_DEPTH_STENCIL_FORCE_STORE_ENABLED : SCE_GXM_DEPTH_STENCIL_FORCE_STORE_DISABLED);

    // Flags 0, no valid region and no sync objects: the vertex sync object is reserved and must be NULL, and nothing
    // here waits on a fragment sync object (the present's scene does, Task 27). A store surface with depth and stencil is
    // always passed (context.h, sceGxmBeginSceneEx).
    TargetSize& size = device_.sizes[surfaces.size_index];
    const int status = sceGxmBeginScene(device_.context, 0, size.target, nullptr, nullptr, nullptr, surfaces.color, &surface);
    if (status < 0) {
        err = pass + ": sceGxmBeginScene failed: " + code_text(status);
        return false;
    }

    *surfaces.color_written = true;
    depth.written = true;
    if (store) depth.stored = true;
    // The scene that ends with this serial draws into these targets (it samples them too if a draw binds them as
    // textures: Task 30 notes that use itself).
    targets_.note_use(plan.surface.color, device_.serials.next);
    if (!scratch) targets_.note_use(plan.surface.depth, device_.serials.next);
    shadow_.scene_began();
    in_scene_ = true;

    // A frame with more scenes on one size than its render target was created for makes the CPU wait in sceGxmBeginScene
    // (spec M17-D3): counted, and logged once per size.
    if (count_scene(size, stats_)) {
        if (overflow_logged_.size() <= surfaces.size_index) overflow_logged_.resize(device_.sizes.size(), false);
        if (!overflow_logged_[surfaces.size_index]) {
            overflow_logged_[surfaces.size_index] = true;
            if (log_) {
                log_("gxm target size " + std::to_string(size.width) + "x" + std::to_string(size.height) + ": scene " +
                     std::to_string(size.scenes_this_frame) + " of the frame is beyond its scenesPerFrame " +
                     std::to_string(size.scenes_per_frame) + " (the CPU waits in sceGxmBeginScene); counted, logged once per size");
            }
        }
    }
    return true;
}

bool SceneRunner::draw_clear(const ClearDraw& clear, const ClearPrograms& programs, ClearVertexSlot& slot, std::string& err) {
    if (!in_scene_) {
        err = "draw_clear: no scene is open";
        return false;
    }
    if (programs.vertex == nullptr || programs.fragment == nullptr) {
        err = "draw_clear: the clear programs are missing (bank entries ClearVertex and ClearFragment)";
        return false;
    }
    if (device_.sequential_indices.base == nullptr) {
        err = "draw_clear: Device::sequential_indices is not allocated";
        return false;
    }

    // One oversized triangle in clip space with w = 1: (-1,-1), (3,-1), (-1,3) covers the whole clip square, so with the
    // full-target viewport every pixel of the target is drawn. z is the clear depth itself (z offset 0, scale 1). The colour
    // is exact byte / 255 (clear.rgba is to_byte of the RHI's floats), so the fragment program's half-float result converts
    // back to the stored byte (clear.frag.cg).
    void* memory = slot.reserve(kClearVertexBytes, kClearVertexAlign, err);
    if (memory == nullptr) return false;
    ClearVertex* vertices = static_cast<ClearVertex*>(memory);
    const float corners[kClearVertexCount][2] = {{-1.0f, -1.0f}, {3.0f, -1.0f}, {-1.0f, 3.0f}};
    for (uint32_t i = 0; i < kClearVertexCount; ++i) {
        vertices[i].position[0] = corners[i][0];
        vertices[i].position[1] = corners[i][1];
        vertices[i].position[2] = clear.z;
        vertices[i].position[3] = 1.0f;
        for (int lane = 0; lane < 4; ++lane) vertices[i].colour[lane] = clear.color ? float(clear.rgba[lane]) / 255.0f : 0.0f;
    }

    // Programs, then the stream, then the raster state, as the shadow's emit order has it (state_shadow.h).
    sceGxmSetVertexProgram(device_.context, programs.vertex);
    sceGxmSetFragmentProgram(device_.context, programs.fragment);
    int status = sceGxmSetVertexStream(device_.context, 0, vertices);
    if (status < 0) {
        err = "draw_clear: sceGxmSetVertexStream failed: " + code_text(status);
        return false;
    }
    BoundState state = clear_raster_state(clear);
    // Stencil ALWAYS / REPLACE with mask 0xFF only when the clear covers stencil; otherwise the stencil planes are left
    // alone, whatever the ops (M17-D4a).
    if (!clear.stencil) state.stencil.read_mask = state.stencil.write_mask = 0;
    constexpr Field kRaster = Field::Depth | Field::Stencil | Field::Cull | Field::PolygonMode | Field::FragmentEnable |
                              Field::Viewport | Field::RegionClip;
    emit_raster_fields(device_.context, state, kRaster, true);

    // The GPU draws only indexed primitives: indices 0, 1, 2 from the static sequential buffer (M17-D5).
    status = sceGxmDraw(device_.context, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, device_.sequential_indices.base,
                        kClearVertexCount);
    // Whatever happened, the bindings the clear set are no longer what the shadow thinks.
    shadow_.invalidate(clear_touched_fields());
    if (status < 0) {
        err = "draw_clear: sceGxmDraw failed: " + code_text(status);
        return false;
    }
    return true;
}

bool SceneRunner::end_scene(std::string& err) {
    if (!in_scene_) {
        err = "end_scene: no scene is open";
        return false;
    }
    // The scene signals the fragment notification {word, next} (the slots, textures and targets retire by it, M17-D2,
    // D5) and the vertex notification {vertex_word, next}: the frame arenas the scene drew from are free once its vertex
    // work is done (spec M17-D5a item 4).
    SceGxmNotification vertex;
    vertex.address = device_.serials.vertex_word;
    vertex.value = device_.serials.next;
    SceGxmNotification fragment;
    fragment.address = device_.serials.word;
    fragment.value = device_.serials.next;
    const int status = sceGxmEndScene(device_.context, &vertex, &fragment);
    if (status < 0) {
        err = "end_scene: sceGxmEndScene failed: " + code_text(status);
        return false;
    }
    // submitted = next++: from here on this is the newest serial a wait may name (spec M17-D2).
    device_.serials.submitted = device_.serials.next++;
    in_scene_ = false;
    return true;
}

}  // namespace rhi::gxm::m17::vita
