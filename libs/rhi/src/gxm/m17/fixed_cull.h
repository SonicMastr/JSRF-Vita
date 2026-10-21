#pragma once
// Spec M18-D4.19: the GXM renderer's culling of fixed-function draws wholly beyond a side plane of the clip volume. The
// census counted them (D4.16: 40 of the title's 327 fixed-function draws a frame, 12,900 of its 126,800 vertices
// shaded); the GPU shades a draw's vertices before it culls its triangles, and the render thread spends its per-draw
// work on them. Portable code with no libgxm include: tests/rhi/test_gxm_fixed_cull.cpp runs it on the PC.
//
// The fixed program's clip position is (x, y, z, 1) times WORLD x VIEW x PROJECTION as row vectors, and its clip x, y
// and w go to the GPU unchanged (fixed_vertex_cg.cpp: transform_rows, out_clip). x - w, x + w, y - w and y + w are affine
// in the object-space position, so their least value over the box around a run's positions is at one of its 8 corners,
// and every vertex of the run is at least as far beyond the plane. A draw is culled only when every corner is in front
// of the camera (w above a small floor: GXM's W clamp changes what a vertex behind it draws, spec M17-D4) and beyond the
// same side plane by a margin far above the float rounding of the GPU's transform. The near and far planes are not
// used. A triangle whose vertices all lie in one half-space lies in it whole, so such a draw shows no pixel on the Xbox
// either (D3D clips to the viewport, which the clip volume maps to).
#include <cstddef>
#include <cstdint>

#include <rhi/draw_types.h>

namespace rhi::gxm::m17 {

// The object-space box of a run's positions.
struct PositionBox {
    float lo[3] = {0, 0, 0};
    float hi[3] = {0, 0, 0};
};

// The box of the x, y and z of every whole vertex of `run` (`bytes` bytes, `layout.stride` apart): false when the layout
// has no Float3 or Float4 position, there is no whole vertex, or a coordinate is not finite (such a run is never culled).
bool position_box(const uint8_t* run, size_t bytes, const VertexLayout& layout, PositionBox& box);

// Whether every corner of `box` through `world_view_proj` (D3D's row-major matrix, row vectors: VertexUniforms) has
// w > 2^-10 and lies beyond one side plane by more than 2^-10 x (|x or y| + |w|) + 2^-20. False for a non-finite result.
bool box_outside_clip(const PositionBox& box, const float world_view_proj[16]);

}  // namespace rhi::gxm::m17
