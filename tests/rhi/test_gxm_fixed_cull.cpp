// Spec M18-D4.19: a fixed-function draw whose vertices all lie beyond one side plane of the clip volume (x > w, x < -w,
// y > w or y < -w) draws no pixel, but the GPU would shade its vertices before culling its triangles. The renderer
// skips it from a box around its run's positions: every corner in front of the camera (w > 0) and beyond the same
// plane by a margin. The fixed program's clip x, y and w are (x, y, z, 1) times WORLD x VIEW x PROJECTION as row
// vectors (fixed_vertex_cg.cpp transform_rows), so the box's corners bound every vertex's.
#include <doctest/doctest.h>

#include "gxm/m17/fixed_cull.h"

#include <array>
#include <cstring>
#include <limits>
#include <vector>

namespace m17 = rhi::gxm::m17;

namespace {

rhi::VertexLayout float3_layout(uint16_t stride = 12) {
    rhi::VertexLayout layout;
    layout.stride = stride;
    layout.count = 1;
    layout.attributes[0] = {rhi::AttribSlot::Position, rhi::AttribType::Float3, 0};
    return layout;
}

std::vector<uint8_t> run_of(const std::vector<std::array<float, 3>>& points, uint16_t stride = 12) {
    std::vector<uint8_t> bytes(points.size() * stride, 0);
    for (size_t i = 0; i < points.size(); ++i) std::memcpy(bytes.data() + i * stride, points[i].data(), 12);
    return bytes;
}

// The identity WORLD x VIEW x PROJECTION: clip = (x, y, z, 1).
struct Identity {
    float m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
};

}  // namespace

TEST_CASE("fixed cull: the box of a run's positions, and none for a run with a NaN or no float position") {
    const auto bytes = run_of({{1, -2, 3}, {-4, 5, 0.5f}, {2, 2, -1}});
    m17::PositionBox box;
    REQUIRE(m17::position_box(bytes.data(), bytes.size(), float3_layout(), box));
    CHECK(box.lo[0] == -4); CHECK(box.hi[0] == 2);
    CHECK(box.lo[1] == -2); CHECK(box.hi[1] == 5);
    CHECK(box.lo[2] == -1); CHECK(box.hi[2] == 3);

    auto nan = run_of({{1, 2, 3}, {std::numeric_limits<float>::quiet_NaN(), 0, 0}});
    CHECK_FALSE(m17::position_box(nan.data(), nan.size(), float3_layout(), box));
    auto inf = run_of({{1, 2, 3}, {std::numeric_limits<float>::infinity(), 0, 0}});
    CHECK_FALSE(m17::position_box(inf.data(), inf.size(), float3_layout(), box));
    rhi::VertexLayout none;
    none.stride = 12;
    CHECK_FALSE(m17::position_box(bytes.data(), bytes.size(), none, box));
    CHECK_FALSE(m17::position_box(bytes.data(), 11, float3_layout(), box));   // no whole vertex

    // A Float4 position counts its x, y and z only (the program uses (xyz, 1)), at its offset in a wider stride.
    rhi::VertexLayout wide;
    wide.stride = 20;
    wide.count = 1;
    wide.attributes[0] = {rhi::AttribSlot::Position, rhi::AttribType::Float4, 4};
    std::vector<uint8_t> four(40, 0);
    const float a[4] = {1, 2, 3, 99}, b[4] = {-1, 0, 7, -99};
    std::memcpy(four.data() + 4, a, 16);
    std::memcpy(four.data() + 24, b, 16);
    REQUIRE(m17::position_box(four.data(), four.size(), wide, box));
    CHECK(box.lo[0] == -1); CHECK(box.hi[2] == 7);
}

TEST_CASE("fixed cull: a box beyond one side plane is culled; one that crosses, or reaches behind the camera, is not") {
    const Identity m;
    m17::PositionBox right{{2, 0, 0.5f}, {3, 0.5f, 0.5f}};
    CHECK(m17::box_outside_clip(right, m.m));       // x > w = 1 at every corner
    m17::PositionBox above{{0, 1.5f, 0}, {0.5f, 4, 1}};
    CHECK(m17::box_outside_clip(above, m.m));       // y > w
    m17::PositionBox left{{-9, -0.5f, 0}, {-1.5f, 0.5f, 0}};
    CHECK(m17::box_outside_clip(left, m.m));        // x < -w
    m17::PositionBox crossing{{-2, 0, 0.5f}, {2, 0.5f, 0.5f}};
    CHECK_FALSE(m17::box_outside_clip(crossing, m.m));
    m17::PositionBox inside{{-0.5f, -0.5f, 0}, {0.5f, 0.5f, 1}};
    CHECK_FALSE(m17::box_outside_clip(inside, m.m));
    // Touching the plane (x = w) is not beyond it, nor is a hair past it inside the margin.
    m17::PositionBox touching{{1, 0, 0}, {2, 0, 0}};
    CHECK_FALSE(m17::box_outside_clip(touching, m.m));
    m17::PositionBox hair{{1.0000001f, 0, 0}, {2, 0, 0}};
    CHECK_FALSE(m17::box_outside_clip(hair, m.m));

    // w = z: a corner at or behind the camera (w <= 0) keeps the draw, whatever x is (GXM's W clamp, spec M17-D4).
    Identity perspective;
    perspective.m[11] = 1;   // column 3, row 2: w = z
    perspective.m[15] = 0;
    m17::PositionBox ahead{{5, 0, 1}, {6, 0, 2}};
    CHECK(m17::box_outside_clip(ahead, perspective.m));        // x in [5, 6], w in [1, 2]: x > w
    m17::PositionBox behind{{5, 0, -1}, {6, 0, 2}};
    CHECK_FALSE(m17::box_outside_clip(behind, perspective.m));
    // A non-finite matrix culls nothing.
    Identity broken;
    broken.m[0] = std::numeric_limits<float>::quiet_NaN();
    CHECK_FALSE(m17::box_outside_clip(right, broken.m));
}
