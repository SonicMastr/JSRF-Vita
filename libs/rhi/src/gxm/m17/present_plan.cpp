#include "gxm/m17/present_plan.h"

namespace rhi::gxm::m17 {

namespace {

// libgxm's viewport for the present: (xOffset, xScale, yOffset, yScale) = (480, 480, 272, -272), the 960x544 target
// mapped from clip space [-1, 1], with y flipped (spec M17-D4). A column x in the display is clip x (x - 480) / 480.
float clip_x_for_column(uint32_t column) { return (float(column) - 480.0f) / 480.0f; }

PresentVertex vertex(float clip_x, float clip_y, float u, float v) {
    PresentVertex result{};
    result.position[0] = clip_x;
    result.position[1] = clip_y;
    result.position[2] = 0.0f;
    result.position[3] = 1.0f;
    result.uv[0] = u;
    result.uv[1] = v;
    return result;
}

}  // namespace

PresentQuad present_quad() {
    const float left = clip_x_for_column(kPresentX);
    const float right = clip_x_for_column(kPresentX + kPresentWidth);
    PresentQuad quad{};
    // Clip y +1 is the top row, which shows the back buffer's first row (v = 0); clip y -1 shows its last (v = 1).
    quad.vertices[0] = vertex(left, -1.0f, 0.0f, 1.0f);
    quad.vertices[1] = vertex(right, -1.0f, 1.0f, 1.0f);
    quad.vertices[2] = vertex(left, 1.0f, 0.0f, 0.0f);
    quad.vertices[3] = vertex(right, 1.0f, 1.0f, 0.0f);
    const uint16_t indices[6] = {0, 1, 2, 2, 1, 3};
    for (int i = 0; i < 6; ++i) quad.indices[i] = indices[i];
    return quad;
}

BoundState present_raster_state() {
    BoundState state;   // the defaults are depth ALWAYS without write, stencil off (ALWAYS/KEEP), no cull, FILL, enabled
    state.depth.func = DepthFunc::Always;
    state.depth.write = false;
    state.cull = CullMode::None;
    state.polygon = PolygonMode::TriangleFill;
    state.fragment_enabled = true;
    state.viewport.x = 0;
    state.viewport.y = 0;
    state.viewport.width = float(kDisplayTargetWidth);
    state.viewport.height = float(kDisplayTargetHeight);
    state.viewport.min_z = 0.0f;
    state.viewport.max_z = 1.0f;
    state.region_clip = RegionClip{};
    return state;
}

Field present_touched_fields() {
    return Field::VertexProgram | Field::FragmentProgram | Field::Stream0 | texture_field(0) | Field::Depth |
           Field::Stencil | Field::Cull | Field::PolygonMode | Field::FragmentEnable | Field::Viewport |
           Field::RegionClip | Field::VertexDefault | Field::FragmentDefault;
}

}  // namespace rhi::gxm::m17
