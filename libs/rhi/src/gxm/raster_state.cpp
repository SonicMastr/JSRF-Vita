#include "raster_state.h"
#include <algorithm>
#include <cmath>
namespace rhi::gxm {
RasterState raster_state(const PipelineState& pipeline) {
    RasterState state;
    state.depth = pipeline.depth_enable ? pipeline.depth_func : CompareFunc::Always;
    state.depth_write = pipeline.depth_enable && pipeline.depth_write;
    if (pipeline.stencil.enable) state.stencil = pipeline.stencil;
    if (pipeline.cull != CullMode::None) {
        // SDK context.h: winding is evaluated in screen space.
        const bool clockwise = (pipeline.front_face == FrontFace::Clockwise) ==
                               (pipeline.cull == CullMode::Front);
        state.cull = clockwise ? CulledWinding::Clockwise : CulledWinding::CounterClockwise;
    }
    return state;
}
RasterState clear_state(const ClearOp& clear) {
    RasterState state;
    state.depth_write = clear.depth;
    state.fragment_enable = clear.color;
    if (clear.stencil) {
        state.stencil.enable = true;
        state.stencil.pass = StencilOp::Replace;
        state.stencil.ref = clear.s;
    }
    return state;
}
bool operator==(const RasterState& a, const RasterState& b) {
    const auto& x = a.stencil; const auto& y = b.stencil;
    return a.depth == b.depth && a.depth_write == b.depth_write &&
        a.fragment_enable == b.fragment_enable && a.cull == b.cull &&
        x.enable == y.enable && x.func == y.func && x.ref == y.ref &&
        x.read_mask == y.read_mask && x.write_mask == y.write_mask &&
        x.fail == y.fail && x.depth_fail == y.depth_fail && x.pass == y.pass;
}
bool depth_stencil_work(const FrameList& frame) {
    for (size_t pass = 0; pass < frame.pass_count(); ++pass)
        if (frame.pass_clear(pass).depth || frame.pass_clear(pass).stencil) return true;
    for (const auto& clear : frame.clears()) if (clear.depth || clear.stencil) return true;
    for (const auto& draw : frame.draws())
        if (draw.pipeline.depth_enable || draw.pipeline.stencil.enable) return true;
    return false;
}
bool valid_viewport(const Viewport& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.width) &&
        std::isfinite(v.height) && std::isfinite(v.min_z) && std::isfinite(v.max_z) &&
        v.width > 0 && v.height > 0 && v.x >= 0 && v.y >= 0 &&
        v.x + v.width <= 640 && v.y + v.height <= 480 &&
        v.min_z >= 0 && v.max_z <= 1 && v.min_z <= v.max_z;
}
bool needs_depth_history(const FrameList& frame, bool stored) {
    if (!stored || !depth_stencil_work(frame)) return false;
    // M16-D8 / SDK surface.h: initial values come from the background when
    // not force-loading. A leading full-plane clear replaces both histories
    // before any draw can observe them; later clears cannot justify this.
    const auto& clear = frame.pass_clear(0);
    return !(clear.depth && clear.stencil);
}
bool valid_clear(const ClearOp& op) {
    if (op.depth && (!std::isfinite(op.z) || op.z < 0 || op.z > 1)) return false;
    if (op.color) for (float value : op.rgba) if (!std::isfinite(value)) return false;
    return true;
}
void clear_vertices(const ClearOp& op, float (&vertices)[3][8]) {
    const float positions[3][2] = {{-1, 1}, {3, 1}, {-1, -3}};
    for (unsigned i = 0; i < 3; ++i) {
        vertices[i][0] = positions[i][0]; vertices[i][1] = positions[i][1];
        vertices[i][2] = op.depth ? op.z : 0; vertices[i][3] = 1;
        for (unsigned lane = 0; lane < 4; ++lane)
            vertices[i][4 + lane] = op.color ? std::clamp(op.rgba[lane], 0.0f, 1.0f) : 0;
    }
}
} // namespace rhi::gxm
