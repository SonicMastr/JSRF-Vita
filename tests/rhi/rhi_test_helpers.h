#pragma once
// Builders shared by the rhi tests: vertices in the pre-transformed shape (a float4 clip-space position, then a float4
// colour) and a draw whose pixels are the vertex colour.
#include <rhi/rhi.h>

#include <cstdint>
#include <string>
#include <vector>

namespace rhi_test {

struct ColorVertex {
    float position[4];
    float diffuse[4];
};
static_assert(sizeof(ColorVertex) == 32);

inline rhi::VertexLayout color_vertex_layout() {
    rhi::VertexLayout layout;
    layout.stride = sizeof(ColorVertex);
    layout.count = 2;
    layout.attributes[0] = {rhi::AttribSlot::Position, rhi::AttribType::Float4, 0};
    layout.attributes[1] = {rhi::AttribSlot::Diffuse, rhi::AttribType::Float4, 16};
    return layout;
}

// A pre-transformed, untextured, non-indexed triangle-list draw of `vertices`: stage 0 selects DIFFUSE for colour and
// alpha. The vertices go into `frame`'s arena.
inline rhi::DrawCall color_draw(rhi::FrameList& frame, const std::vector<ColorVertex>& vertices) {
    rhi::DrawCall d;
    d.program.vertex = rhi::VertexMode::PreTransformed;
    d.program.stages[0].color_op = rhi::StageOp::SelectArg1;
    d.program.stages[0].color_arg1 = rhi::StageArg::Diffuse;
    d.program.stages[0].alpha_op = rhi::StageOp::SelectArg1;
    d.program.stages[0].alpha_arg1 = rhi::StageArg::Diffuse;
    d.layout = color_vertex_layout();
    d.vertices = frame.append(vertices.data(), vertices.size() * sizeof(ColorVertex));
    d.prim = rhi::Prim::TriangleList;
    d.count = uint32_t(vertices.size());
    return d;
}

// One triangle that covers the whole target: clip-space (-1,-1), (-1,3) and (3,-1) enclose the [-1,1] square.
inline std::vector<ColorVertex> full_screen_triangle(float r, float g, float b, float a) {
    return {{{-1, -1, 0.5f, 1}, {r, g, b, a}}, {{-1, 3, 0.5f, 1}, {r, g, b, a}}, {{3, -1, 0.5f, 1}, {r, g, b, a}}};
}

// Whether create_gles2_backend failed for want of a driver (no OpenGL ES 2.0 context, or an entry point, extension or
// uniform capacity it needs: libs/rhi/src/gles2/gl_api.cpp, gl_driver.h), which skips a test, rather than in the
// backend's own programs, which fails it.
inline bool gles2_unavailable(const std::string& err) {
    return err.rfind("SDL_GL_CreateContext", 0) == 0 || err.find(" lacks ") != std::string::npos ||
           err.rfind("the OpenGL ES 2.0 context has no ", 0) == 0;
}

}  // namespace rhi_test
