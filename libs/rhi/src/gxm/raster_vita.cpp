#include "raster_vita.h"
namespace rhi::gxm {
void set_raster(SceGxmContext* context, const RasterState& state) {
    // SDK context.h: with two-sided disabled the front state applies to both
    // windings. RHI supplies a single stencil/depth state for the whole draw.
    constexpr SceGxmDepthFunc depth[] = {SCE_GXM_DEPTH_FUNC_NEVER, SCE_GXM_DEPTH_FUNC_LESS,
        SCE_GXM_DEPTH_FUNC_EQUAL, SCE_GXM_DEPTH_FUNC_LESS_EQUAL, SCE_GXM_DEPTH_FUNC_GREATER,
        SCE_GXM_DEPTH_FUNC_NOT_EQUAL, SCE_GXM_DEPTH_FUNC_GREATER_EQUAL, SCE_GXM_DEPTH_FUNC_ALWAYS};
    constexpr SceGxmStencilFunc compare[] = {SCE_GXM_STENCIL_FUNC_NEVER, SCE_GXM_STENCIL_FUNC_LESS,
        SCE_GXM_STENCIL_FUNC_EQUAL, SCE_GXM_STENCIL_FUNC_LESS_EQUAL, SCE_GXM_STENCIL_FUNC_GREATER,
        SCE_GXM_STENCIL_FUNC_NOT_EQUAL, SCE_GXM_STENCIL_FUNC_GREATER_EQUAL, SCE_GXM_STENCIL_FUNC_ALWAYS};
    constexpr SceGxmStencilOp op[] = {SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_ZERO,
        SCE_GXM_STENCIL_OP_REPLACE, SCE_GXM_STENCIL_OP_INCR, SCE_GXM_STENCIL_OP_DECR,
        SCE_GXM_STENCIL_OP_INVERT, SCE_GXM_STENCIL_OP_INCR_WRAP, SCE_GXM_STENCIL_OP_DECR_WRAP};
    constexpr SceGxmCullMode cull[] = {SCE_GXM_CULL_NONE, SCE_GXM_CULL_CW, SCE_GXM_CULL_CCW};
    const auto& stencil = state.stencil;
    sceGxmSetTwoSidedEnable(context, SCE_GXM_TWO_SIDED_DISABLED);
    sceGxmSetCullMode(context, cull[unsigned(state.cull)]);
    sceGxmSetFrontDepthFunc(context, depth[unsigned(state.depth)]);
    sceGxmSetFrontDepthWriteEnable(context, state.depth_write ? SCE_GXM_DEPTH_WRITE_ENABLED : SCE_GXM_DEPTH_WRITE_DISABLED);
    sceGxmSetFrontStencilFunc(context, compare[unsigned(stencil.func)], op[unsigned(stencil.fail)],
        op[unsigned(stencil.depth_fail)], op[unsigned(stencil.pass)],
        stencil.enable ? stencil.read_mask : 0, stencil.enable ? stencil.write_mask : 0);
    sceGxmSetFrontStencilRef(context, stencil.ref);
    sceGxmSetFrontFragmentProgramEnable(context, state.fragment_enable ? SCE_GXM_FRAGMENT_PROGRAM_ENABLED : SCE_GXM_FRAGMENT_PROGRAM_DISABLED);
}
void set_viewport(SceGxmContext* context, const Viewport& v) {
    // SDK sceGxmSetViewport: screen = offset + scale * clip/W; RHI Y is down.
    sceGxmSetViewport(context, v.x + v.width * .5f, v.width * .5f,
        v.y + v.height * .5f, -v.height * .5f,
        (v.max_z + v.min_z) * .5f, (v.max_z - v.min_z) * .5f);
}
} // namespace rhi::gxm
