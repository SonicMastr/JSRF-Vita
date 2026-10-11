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
RasterState raster_state(const PipelineState&, bool depth_attachment = true);
RasterState clear_state(const ClearOp&);
bool operator==(const RasterState&, const RasterState&);
bool depth_stencil_work(const FrameList&);
std::vector<bool> depth_stencil_work_by_pass(const FrameList&);
bool needs_depth_history(const FrameList&, bool stored, size_t pass = 0);
bool valid_viewport(const Viewport&, uint32_t width = 640, uint32_t height = 480);
bool valid_clear(const ClearOp&);
void clear_vertices(const ClearOp&, float (&vertices)[3][8]);
} // namespace rhi::gxm
