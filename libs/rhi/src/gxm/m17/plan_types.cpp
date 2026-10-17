#include "gxm/m17/plan_types.h"

namespace rhi::gxm::m17 {

DepthFunc to_gxm(rhi::CompareFunc func) {
    switch (func) {
        case rhi::CompareFunc::Never: return DepthFunc::Never;
        case rhi::CompareFunc::Less: return DepthFunc::Less;
        case rhi::CompareFunc::Equal: return DepthFunc::Equal;
        case rhi::CompareFunc::LessEqual: return DepthFunc::LessEqual;
        case rhi::CompareFunc::Greater: return DepthFunc::Greater;
        case rhi::CompareFunc::NotEqual: return DepthFunc::NotEqual;
        case rhi::CompareFunc::GreaterEqual: return DepthFunc::GreaterEqual;
        case rhi::CompareFunc::Always: return DepthFunc::Always;
    }
    return DepthFunc::Always;
}

StencilOp to_gxm(rhi::StencilOp op) {
    switch (op) {
        case rhi::StencilOp::Keep: return StencilOp::Keep;
        case rhi::StencilOp::Zero: return StencilOp::Zero;
        case rhi::StencilOp::Replace: return StencilOp::Replace;
        case rhi::StencilOp::IncrementClamp: return StencilOp::Increment;
        case rhi::StencilOp::DecrementClamp: return StencilOp::Decrement;
        case rhi::StencilOp::Invert: return StencilOp::Invert;
        case rhi::StencilOp::IncrementWrap: return StencilOp::IncrementWrap;
        case rhi::StencilOp::DecrementWrap: return StencilOp::DecrementWrap;
    }
    return StencilOp::Keep;
}

TextureFilter to_gxm(rhi::Filter filter) {
    return filter == rhi::Filter::Point ? TextureFilter::Point : TextureFilter::Linear;
}

AddressMode to_gxm(rhi::AddressMode mode) {
    switch (mode) {
        case rhi::AddressMode::Wrap: return AddressMode::Repeat;
        case rhi::AddressMode::Mirror: return AddressMode::Mirror;
        case rhi::AddressMode::Clamp: return AddressMode::Clamp;
    }
    return AddressMode::Repeat;
}

GxmPrimitive to_gxm_primitive(rhi::Prim prim) {
    switch (prim) {
        case rhi::Prim::TriangleList: return GxmPrimitive::Triangles;
        case rhi::Prim::TriangleStrip: return GxmPrimitive::TriangleStrip;
        case rhi::Prim::LineList:
        case rhi::Prim::LineStrip: return GxmPrimitive::Lines;   // no GXM line strip (M17-D5)
        case rhi::Prim::PointList: return GxmPrimitive::Points;
    }
    return GxmPrimitive::Triangles;
}

PolygonMode to_polygon_mode(rhi::Prim prim) {
    switch (prim) {
        case rhi::Prim::TriangleList:
        case rhi::Prim::TriangleStrip: return PolygonMode::TriangleFill;
        case rhi::Prim::LineList:
        case rhi::Prim::LineStrip: return PolygonMode::Line;
        case rhi::Prim::PointList: return PolygonMode::Point;
    }
    return PolygonMode::TriangleFill;
}

DrawPlan make_draw_plan(const rhi::DrawCall& call, bool depth_attachment) {
    const rhi::PipelineState& pipeline = call.pipeline;
    DrawPlan plan;
    plan.primitive = to_gxm_primitive(call.prim);
    plan.polygon_mode = to_polygon_mode(call.prim);
    const bool depth_test = depth_attachment && pipeline.depth_enable;
    plan.depth_func = depth_test ? to_gxm(pipeline.depth_func) : DepthFunc::Always;
    plan.depth_write = depth_test && pipeline.depth_write;
    if (pipeline.cull != rhi::CullMode::None) {
        // The same rule as rhi::gxm::raster_state (SDK context.h: winding is evaluated in screen space): culling the
        // front faces of a clockwise-front mesh culls clockwise triangles, culling its back faces culls the others.
        const bool cull_clockwise = (pipeline.front_face == rhi::FrontFace::Clockwise) ==
                                    (pipeline.cull == rhi::CullMode::Front);
        plan.cull = cull_clockwise ? CullMode::Clockwise : CullMode::CounterClockwise;
    }
    return plan;
}

}  // namespace rhi::gxm::m17
