#pragma once
// M17-D13: what the present scene draws and the state it binds (plan Task 27). Portable code with no libgxm include;
// vita/display_vita.cpp turns this into libgxm calls and tests/rhi/test_gxm_present_plan.cpp pins the decisions.
//
// The present scene samples the 640x480 back buffer with the hardware bilinear filter into the centred 725x544
// rectangle of the 960x544 display, and never writes outside it, so the bars stay black (the display buffers are
// zeroed once at allocation and nothing else writes them). 725 = 544 x 4/3 rounded; the rectangle is centred with the
// odd column on the right: 117 black columns on the left, 118 on the right.
#include <cstdint>

#include "gxm/m17/state_shadow.h"

namespace rhi::gxm::m17 {

constexpr uint32_t kPresentX = 117;
constexpr uint32_t kPresentWidth = 725;
constexpr uint32_t kPresentHeight = 544;
constexpr uint32_t kDisplayTargetWidth = 960;
constexpr uint32_t kDisplayTargetHeight = 544;

// One vertex of the present quad, as the synthetic present program reads it (shaders/present.vert.cg: position is
// ATTR0 float4, uv ATTR1 float2; SDK 3.5's compiler reflects the float2 as four components, so the stream supplies
// two floats and padding). The stride is 32 bytes.
struct PresentVertex {
    float position[4];   // clip space, w = 1; z is unused (the present scene has no depth surface)
    float uv[2];         // the back buffer coordinate, v = 0 at its first row
    float padding[2];
};
constexpr uint32_t kPresentVertexStride = sizeof(PresentVertex);
static_assert(sizeof(PresentVertex) == 32, "present vertex stride");

// Two triangles over vertices 0 left-bottom, 1 right-bottom, 2 left-top, 3 right-top.
struct PresentQuad {
    PresentVertex vertices[4];
    uint16_t indices[6];
};

// The quad in clip space for libgxm's viewport (480, 480, 272, -272, ...) of the 960x544 target: clip x of -1 and +1 are
// columns 0 and 960 and clip y of +1 is row 0 (the y scale is negative and programs emit unnegated clip y, spec
// M17-D4), so the rectangle's edges are x = 117 and 842 and its top row shows the back buffer's first row.
PresentQuad present_quad();

// The raster state of the present draw as a BoundState: depth ALWAYS without write, stencil off, no culling, FILL, the
// fragment program enabled, the whole 960x544 viewport (0, 0, 960, 544, 0, 1) and no region clip. The scene has no
// depth surface; the state is set anyway so no sticky state of an earlier scene (libgxm keeps depth, stencil, cull and
// polygon mode across scenes, M17-D4) reaches this draw.
BoundState present_raster_state();

// The shadow fields the present binds behind the shadow's back: both programs, stream 0, texture unit 0, and the
// raster state above, with the default-buffer reservations its program change drops. The execution core calls
// StateShadow::invalidate with this after a present, so the next frame's first draw rebinds them.
Field present_touched_fields();

}  // namespace rhi::gxm::m17
