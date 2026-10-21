#include "gxm/m17/state_shadow.h"

#include "gxm/raster_state.h"

#include <rhi/diffuse_alpha.h>
#include <rhi/vertex_payload.h>

namespace rhi::gxm::m17 {
namespace {

// plan_types.h's mappings carry the SDK values.
DepthFunc to_depth_func(CompareFunc func) { return to_gxm(func); }
StencilOp to_stencil_op(rhi::StencilOp op) { return to_gxm(op); }

bool same_viewport(const Viewport& a, const Viewport& b) {
    return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height && a.min_z == b.min_z &&
           a.max_z == b.max_z;
}

constexpr Field kPrograms = Field::VertexProgram | Field::FragmentProgram;
constexpr Field kDefaults = Field::VertexDefault | Field::FragmentDefault;

}  // namespace

bool operator==(const StencilBound& a, const StencilBound& b) {
    return a.func == b.func && a.ref == b.ref && a.read_mask == b.read_mask && a.write_mask == b.write_mask &&
           a.fail == b.fail && a.depth_fail == b.depth_fail && a.pass == b.pass;
}
bool operator==(const DepthBound& a, const DepthBound& b) { return a.func == b.func && a.write == b.write; }
bool operator==(const RegionClip& a, const RegionClip& b) {
    return a.enabled == b.enabled && a.x_min == b.x_min && a.y_min == b.y_min && a.x_max == b.x_max &&
           a.y_max == b.y_max;
}

Delta StateShadow::diff(const BoundState& wanted) const {
    Delta delta;
    delta.to = wanted;
    // A field is emitted when the shadow does not know it, or knows another value.
    const auto want = [&](Field field, bool differs) {
        if (!any(known_ & field) || differs) delta.changed |= field;
    };

    if (wanted.vertex_program != kUnused) want(Field::VertexProgram, state_.vertex_program != wanted.vertex_program);
    if (wanted.fragment_program != kUnused) {
        // The blend is patched into the fragment program, so it changes the program the context binds.
        want(Field::FragmentProgram,
             state_.fragment_program != wanted.fragment_program || !(state_.blend == wanted.blend));
    }
    for (unsigned i = 0; i < kStreamCount; ++i)
        if (wanted.stream_base[i] != kUnused) want(stream_field(i), state_.stream_base[i] != wanted.stream_base[i]);
    for (unsigned i = 0; i < kUniformBufferSlots; ++i) {
        if (wanted.vertex_buffer[i] != kUnused)
            want(vertex_buffer_field(i), state_.vertex_buffer[i] != wanted.vertex_buffer[i]);
        if (wanted.fragment_buffer[i] != kUnused)
            want(fragment_buffer_field(i), state_.fragment_buffer[i] != wanted.fragment_buffer[i]);
    }
    for (unsigned i = 0; i < kTextureUnits; ++i)
        if (wanted.texture[i] != kUnused) want(texture_field(i), state_.texture[i] != wanted.texture[i]);

    want(Field::Depth, !(state_.depth == wanted.depth));
    want(Field::Stencil, !(state_.stencil == wanted.stencil));
    want(Field::Cull, state_.cull != wanted.cull);
    want(Field::PolygonMode, state_.polygon != wanted.polygon);
    want(Field::FragmentEnable, state_.fragment_enabled != wanted.fragment_enabled);
    want(Field::Viewport, !same_viewport(state_.viewport, wanted.viewport));
    want(Field::RegionClip, !(state_.region_clip == wanted.region_clip));

    // The default-buffer reservation is made again after a program is set (the shadow dropped it) and written again
    // when the values differ. A draw whose program has none (identity 0) reserves nothing.
    const bool program_set = any(delta.changed & kPrograms);
    if (wanted.vertex_default_values != 0)
        want(Field::VertexDefault, program_set || state_.vertex_default_values != wanted.vertex_default_values);
    if (wanted.fragment_default_values != 0)
        want(Field::FragmentDefault, program_set || state_.fragment_default_values != wanted.fragment_default_values);
    return delta;
}

void StateShadow::apply(const Delta& delta) {
    const Field changed = delta.changed;
    const BoundState& to = delta.to;
    const auto take = [&](Field field) { return any(changed & field); };

    if (take(Field::VertexProgram)) state_.vertex_program = to.vertex_program;
    if (take(Field::FragmentProgram)) {
        state_.fragment_program = to.fragment_program;
        state_.blend = to.blend;
    }
    for (unsigned i = 0; i < kStreamCount; ++i)
        if (take(stream_field(i))) state_.stream_base[i] = to.stream_base[i];
    for (unsigned i = 0; i < kUniformBufferSlots; ++i) {
        if (take(vertex_buffer_field(i))) state_.vertex_buffer[i] = to.vertex_buffer[i];
        if (take(fragment_buffer_field(i))) state_.fragment_buffer[i] = to.fragment_buffer[i];
    }
    for (unsigned i = 0; i < kTextureUnits; ++i)
        if (take(texture_field(i))) state_.texture[i] = to.texture[i];
    if (take(Field::Depth)) state_.depth = to.depth;
    if (take(Field::Stencil)) state_.stencil = to.stencil;
    if (take(Field::Cull)) state_.cull = to.cull;
    if (take(Field::PolygonMode)) state_.polygon = to.polygon;
    if (take(Field::FragmentEnable)) state_.fragment_enabled = to.fragment_enabled;
    if (take(Field::Viewport)) state_.viewport = to.viewport;
    if (take(Field::RegionClip)) state_.region_clip = to.region_clip;
    if (take(Field::VertexDefault)) state_.vertex_default_values = to.vertex_default_values;
    if (take(Field::FragmentDefault)) state_.fragment_default_values = to.fragment_default_values;

    known_ |= changed;
    // Setting a program drops the reservations; the delta's own reservations come after the program in the emit order.
    if (take(Field::VertexProgram) || take(Field::FragmentProgram)) {
        known_ &= ~kDefaults;
        known_ |= changed & kDefaults;
    }
}

void StateShadow::scene_began() { invalidate(Field::Viewport | Field::RegionClip | kDefaults); }

void StateShadow::invalidate(Field mask) { known_ &= ~mask; }

PolygonMode polygon_mode_for(rhi::Prim prim) {
    switch (prim) {
    case rhi::Prim::LineList:
    case rhi::Prim::LineStrip: return PolygonMode::Line;
    case rhi::Prim::PointList: return PolygonMode::Point;
    case rhi::Prim::TriangleList:
    case rhi::Prim::TriangleStrip: break;
    }
    return PolygonMode::TriangleFill;
}

BlendKey effective_blend(const PipelineState& pipeline) {
    if (pipeline.color_write_mask != 0) return blend_key(pipeline);
    BlendKey key;
    key.enabled = true;
    key.mask = 0xF;
    key.op = BlendOp::Add;
    key.src = key.alpha_src = BlendFactor::Zero;
    key.dst = key.alpha_dst = BlendFactor::One;
    return key;
}

bool fragment_work_unobservable(const rhi::DrawCall& draw) {
    // No colour reaches the target (rhi::colour_kept: nothing is written, or blend ZERO/ONE ADD), and nothing is
    // discarded: the stage programs discard only for the alpha test, which is off or passes for every fragment (spec
    // M18-D4.15, rhi::alpha_test_certified); register combiners may kill in their texture modes, so they are never
    // taken. No program the renderer runs writes depth.
    // The colour test first: it is false for almost every draw, and the certificate is the costly half.
    if (!rhi::colour_kept(draw.pipeline) || draw.program.combiners) return false;
    return draw.program.alpha_test == CompareFunc::Always || rhi::alpha_test_certified(draw);
}

void set_raster_fields(BoundState& wanted, const rhi::DrawCall& draw, const rhi::Viewport& viewport,
                       bool depth_attachment) {
    set_raster_fields(wanted, draw, viewport, depth_attachment, fragment_work_unobservable(draw));
}

void set_raster_fields(BoundState& wanted, const rhi::DrawCall& draw, const rhi::Viewport& viewport,
                       bool depth_attachment, bool fragment_free) {
    const RasterState raster = raster_state(draw.pipeline, depth_attachment);
    wanted.blend = effective_blend(draw.pipeline);
    wanted.depth = DepthBound{to_depth_func(raster.depth), raster.depth_write};
    wanted.stencil = StencilBound{};   // raster_state() leaves a disabled stencil at its defaults: ALWAYS, KEEP, KEEP, KEEP
    if (raster.stencil.enable) {
        const StencilState& s = raster.stencil;
        wanted.stencil = StencilBound{to_depth_func(s.func), s.ref, s.read_mask, s.write_mask,
                                      to_stencil_op(s.fail), to_stencil_op(s.depth_fail), to_stencil_op(s.pass)};
    }
    switch (raster.cull) {
    case CulledWinding::None: wanted.cull = CullMode::None; break;
    case CulledWinding::Clockwise: wanted.cull = CullMode::Clockwise; break;
    case CulledWinding::CounterClockwise: wanted.cull = CullMode::CounterClockwise; break;
    }
    wanted.polygon = polygon_mode_for(draw.prim);
    // Spec M18-D4.14: a draw whose fragment work changes nothing runs on the ISP alone (depth, stencil, no USSE).
    wanted.fragment_enabled = raster.fragment_enable && !fragment_free;
    wanted.viewport = viewport;
}

rhi::Viewport draw_viewport(const rhi::DrawCall& draw, bool gles2_compat) {
    if (draw.program.vertex == rhi::VertexMode::Nv2a && draw.vertex_data)
        return rhi::Viewport{0, 0, draw.vertex_data->width(), draw.vertex_data->height(), 0, 1};
    rhi::Viewport viewport = draw.viewport;
    if (gles2_compat) {
        // float to int truncates toward zero, as gles2_backend.cpp's GLint(viewport.x) does.
        viewport.x = float(int(viewport.x));
        viewport.y = float(int(viewport.y));
    }
    return viewport;
}

Field clear_touched_fields() {
    return kPrograms | Field::Stream0 | Field::Depth | Field::Stencil | Field::Cull | Field::PolygonMode |
           Field::FragmentEnable | Field::Viewport | Field::RegionClip | kDefaults;
}

}  // namespace rhi::gxm::m17
