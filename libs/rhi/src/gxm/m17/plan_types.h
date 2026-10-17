#pragma once
// M17 native GXM renderer: the plain types every portable planner shares (spec M17-D4, D5; plan Task 6).
//
// Nothing here includes libgxm. Each enum mirrors an SDK enum and carries the SDK's numeric value, so the Vita-only
// execution core can pass it to libgxm after a cast; that translation unit static_asserts every value against its
// SCE_GXM_* constant (psp2/gxm.h: SceGxmPrimitiveType, SceGxmPolygonMode, SceGxmCullMode, SceGxmDepthFunc,
// SceGxmStencilOp, SceGxmTextureFilter, SceGxmTextureAddrMode). tests/rhi/test_gxm_frame_walk.cpp pins the same values
// on the desktop.
//
// The names AddressMode, CullMode and StencilOp also exist in namespace rhi (draw_types.h) with other values: the
// m17 versions are libgxm's, the rhi ones the recorder's. Code in this namespace writes rhi:: for the latter.
#include <cstdint>

#include <rhi/rhi.h>

namespace rhi::gxm::m17 {

// SceGxmPrimitiveType. GXM has no line strip, and no triangle list order other than the SDK's (M17-D5).
enum class GxmPrimitive : uint32_t {
    Triangles = 0x00000000u,
    Lines = 0x04000000u,
    Points = 0x08000000u,
    TriangleStrip = 0x0C000000u,
};

// SceGxmPolygonMode. libgxm keeps the polygon mode across scenes, and a line or point draw without the matching mode
// draws black or nothing, so the shadow state tracks it (M17-D4, notes/2026-10-11-m16-gxm-lines.md).
enum class PolygonMode : uint32_t {
    TriangleFill = 0x00000000u,
    Line = 0x00008000u,
    Point = 0x00018000u,
};

// SceGxmCullMode. Winding is evaluated in screen space (SDK context.h).
enum class CullMode : uint32_t {
    None = 0u,
    Clockwise = 1u,
    CounterClockwise = 2u,
};

// SceGxmDepthFunc.
enum class DepthFunc : uint32_t {
    Never = 0x00000000u,
    Less = 0x00400000u,
    Equal = 0x00800000u,
    LessEqual = 0x00C00000u,
    Greater = 0x01000000u,
    NotEqual = 0x01400000u,
    GreaterEqual = 0x01800000u,
    Always = 0x01C00000u,
};

// SceGxmStencilOp.
enum class StencilOp : uint32_t {
    Keep = 0u,
    Zero = 1u,
    Replace = 2u,
    Increment = 3u,
    Decrement = 4u,
    Invert = 5u,
    IncrementWrap = 6u,
    DecrementWrap = 7u,
};

// SceGxmTextureFilter, the min and mag filters. The mip filter is a separate texture control word (M17 Task 11).
enum class TextureFilter : uint32_t {
    Point = 0u,
    Linear = 1u,
};

// SceGxmTextureAddrMode, the modes the RHI can ask for.
enum class AddressMode : uint32_t {
    Repeat = 0u,
    Mirror = 1u,
    Clamp = 2u,
};

// What one draw asks libgxm for besides programs, streams and textures, which later planners add: the primitive and
// the polygon mode it needs, the cull winding and the depth test. The shadow state (Task 9) diffs these against what
// is bound.
struct DrawPlan {
    GxmPrimitive primitive = GxmPrimitive::Triangles;
    PolygonMode polygon_mode = PolygonMode::TriangleFill;
    CullMode cull = CullMode::None;
    DepthFunc depth_func = DepthFunc::Always;
    bool depth_write = false;
};

// Table lookups from the recorder's enums. Every RHI value is mapped; callers have passed rhi::validate.
DepthFunc to_gxm(rhi::CompareFunc func);
StencilOp to_gxm(rhi::StencilOp op);
TextureFilter to_gxm(rhi::Filter filter);
AddressMode to_gxm(rhi::AddressMode mode);
// The primitive and polygon mode of an RHI primitive. A line strip is a line list: its indices are generated
// (geometry_plan.h).
GxmPrimitive to_gxm_primitive(rhi::Prim prim);
PolygonMode to_polygon_mode(rhi::Prim prim);

// The plan of one draw. `depth_attachment` is false for a pass with no depth buffer: the depth test then always
// passes and never writes (the same rule as rhi::gxm::raster_state). The cull winding is that function's too: a draw
// culls the faces whose screen-space winding is opposite to the front face it declares.
DrawPlan make_draw_plan(const rhi::DrawCall& call, bool depth_attachment);

}  // namespace rhi::gxm::m17
