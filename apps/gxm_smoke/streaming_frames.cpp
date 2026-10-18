#include "streaming_frames.h"

#include <vector>

namespace gxm_smoke {

rhi::FrameList streaming_frame(uint64_t number, unsigned draws) {
    std::vector<float> vertices(size_t(kStreamingVertices) * 8);
    const float xy[4][2] = {{-1, -1}, {1, -1}, {-1, 1}, {1, 1}};
    for (unsigned i = 0; i < kStreamingVertices; ++i) {
        float* vertex = vertices.data() + size_t(i) * 8;
        vertex[0] = xy[i % 4][0];
        vertex[1] = xy[i % 4][1];
        vertex[2] = .5f;
        vertex[3] = 1;
        vertex[7] = 1;   // alpha; red and green are set per strip below
    }
    rhi::FrameList frame;
    frame.reserve(size_t(draws) * kStreamingDrawBytes, draws);
    frame.begin_frame(number);
    frame.begin_pass({}, {});
    // The presentation frames' draw (fixture_suite.cpp): position and diffuse, every other state the default.
    rhi::DrawCall draw;
    draw.layout.stride = 32;
    draw.layout.count = 2;
    draw.layout.attributes[0] = {rhi::AttribSlot::Position, rhi::AttribType::Float4, 0};
    draw.layout.attributes[1] = {rhi::AttribSlot::Diffuse, rhi::AttribType::Float4, 16};
    draw.prim = rhi::Prim::TriangleStrip;
    draw.count = kStreamingVertices;
    for (unsigned d = 0; d < draws; ++d) {
        const bool green = (d & 1) != 0;
        for (unsigned i = 0; i < kStreamingVertices; ++i) {
            vertices[size_t(i) * 8 + 4] = green ? 0.0f : 1.0f;
            vertices[size_t(i) * 8 + 5] = green ? 1.0f : 0.0f;
        }
        draw.vertices = frame.append(vertices.data(), vertices.size() * sizeof(float));
        frame.draw(draw);
    }
    frame.end_pass();
    frame.present();
    return frame;
}

}  // namespace gxm_smoke
