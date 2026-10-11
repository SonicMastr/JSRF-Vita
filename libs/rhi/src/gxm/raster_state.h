#pragma once
#include <rhi/rhi.h>
namespace rhi::gxm {
enum class CulledWinding { None, Clockwise, CounterClockwise };
struct RasterState {
    CompareFunc depth = CompareFunc::Always;
    bool depth_write = false, fragment_enable = true;
    StencilState stencil;
    CulledWinding cull = CulledWinding::None;
};
RasterState raster_state(const PipelineState&);
RasterState clear_state(const ClearOp&);
bool operator==(const RasterState&, const RasterState&);
bool depth_stencil_work(const FrameList&);
bool needs_depth_history(const FrameList&, bool stored);
bool valid_viewport(const Viewport&);
bool valid_clear(const ClearOp&);
void clear_vertices(const ClearOp&, float (&vertices)[3][8]);
} // namespace rhi::gxm
