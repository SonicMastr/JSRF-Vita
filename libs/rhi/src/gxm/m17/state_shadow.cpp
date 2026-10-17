#include "gxm/m17/state_shadow.h"

#include "gxm/raster_state.h"

namespace rhi::gxm::m17 {
namespace {

// The m17 enums keep rhi's order, so a cast converts them. Pin the order so a change to either side fails to build.
static_assert(unsigned(CompareFunc::Never) == unsigned(DepthFunc::Never) &&
              unsigned(CompareFunc::Less) == unsigned(DepthFunc::Less) &&
              unsigned(CompareFunc::Equal) == unsigned(DepthFunc::Equal) &&
              unsigned(CompareFunc::LessEqual) == unsigned(DepthFunc::LessEqual) &&
              unsigned(CompareFunc::Greater) == unsigned(DepthFunc::Greater) &&
              unsigned(CompareFunc::NotEqual) == unsigned(DepthFunc::NotEqual) &&
              unsigned(CompareFunc::GreaterEqual) == unsigned(DepthFunc::GreaterEqual) &&
              unsigned(CompareFunc::Always) == unsigned(DepthFunc::Always),
              "DepthFunc follows rhi::CompareFunc");
static_assert(unsigned(rhi::StencilOp::Keep) == unsigned(StencilOp::Keep) &&
              unsigned(rhi::StencilOp::Zero) == unsigned(StencilOp::Zero) &&
              unsigned(rhi::StencilOp::Replace) == unsigned(StencilOp::Replace) &&
              unsigned(rhi::StencilOp::IncrementClamp) == unsigned(StencilOp::Increment) &&
              unsigned(rhi::StencilOp::DecrementClamp) == unsigned(StencilOp::Decrement) &&
              unsigned(rhi::StencilOp::Invert) == unsigned(StencilOp::Invert) &&
              unsigned(rhi::StencilOp::IncrementWrap) == unsigned(StencilOp::IncrementWrap) &&
              unsigned(rhi::StencilOp::DecrementWrap) == unsigned(StencilOp::DecrementWrap),
              "StencilOp follows rhi::StencilOp");

DepthFunc to_depth_func(CompareFunc func) { return static_cast<DepthFunc>(func); }
StencilOp to_stencil_op(rhi::StencilOp op) { return static_cast<StencilOp>(op); }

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
    return PolygonMode::Fill;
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

void set_raster_fields(BoundState& wanted, const rhi::DrawCall& draw, const rhi::Viewport& viewport,
                       bool depth_attachment) {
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
    wanted.fragment_enabled = raster.fragment_enable;
    wanted.viewport = viewport;
}

Field clear_touched_fields() {
    return kPrograms | Field::Stream0 | Field::Depth | Field::Stencil | Field::Cull | Field::PolygonMode |
           Field::FragmentEnable | Field::Viewport | Field::RegionClip | kDefaults;
}

}  // namespace rhi::gxm::m17
