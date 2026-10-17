// M17 Task 27: the present scene's decisions (spec M17-D13) and the constant data in the first block of the texture
// arena (M17-D9a). Portable code with no libgxm call; tests/cmake/vita_gxm/ checks the calls with the recording shim.
#include <doctest/doctest.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include "gxm/m17/present_plan.h"
#include "gxm/m17/state_shadow.h"
#include "gxm/m17/static_data.h"

namespace {
namespace m17 = rhi::gxm::m17;

// The libgxm viewport transform the present scene uses: (480, 480, 272, -272). Clip x of +-1 maps to 0 and 960; clip y
// of +1 to row 0 (spec M17-D4: the y scale is negative and programs emit unnegated clip y).
float screen_x(float clip_x) { return 480.0f + 480.0f * clip_x; }
float screen_y(float clip_y) { return 272.0f - 272.0f * clip_y; }
}  // namespace

TEST_CASE("the present rectangle is 725x544 at x=117 and the bars stay outside it") {
    CHECK(m17::kPresentX == 117);
    CHECK(m17::kPresentWidth == 725);
    CHECK(m17::kPresentHeight == 544);
    // 544 * 4/3 = 725.33 columns, centred in 960: 117 black columns on the left, 118 on the right.
    CHECK(m17::kPresentX + m17::kPresentWidth + 118 == 960);

    const m17::PresentQuad quad = m17::present_quad();
    const float left = screen_x(quad.vertices[0].position[0]);
    const float right = screen_x(quad.vertices[1].position[0]);
    CHECK(std::fabs(left - 117.0f) < 1e-3f);
    CHECK(std::fabs(right - 842.0f) < 1e-3f);
    // Full height: clip y -1 and +1 are rows 544 and 0.
    CHECK(screen_y(quad.vertices[0].position[1]) == doctest::Approx(544.0f));
    CHECK(screen_y(quad.vertices[2].position[1]) == doctest::Approx(0.0f));
    // Nothing leaves the rectangle: no vertex is outside x in [117, 842] or y in [0, 544].
    for (const m17::PresentVertex& vertex : quad.vertices) {
        CHECK(screen_x(vertex.position[0]) >= 117.0f - 1e-3f);
        CHECK(screen_x(vertex.position[0]) <= 842.0f + 1e-3f);
        CHECK(vertex.position[3] == 1.0f);
    }
}

TEST_CASE("the quad samples the whole 640x480 back buffer: top row at clip y +1, v grows downwards") {
    const m17::PresentQuad quad = m17::present_quad();
    // Vertices: 0 left-bottom, 1 right-bottom, 2 left-top, 3 right-top.
    CHECK(quad.vertices[0].uv[0] == 0.0f);
    CHECK(quad.vertices[0].uv[1] == 1.0f);
    CHECK(quad.vertices[1].uv[0] == 1.0f);
    CHECK(quad.vertices[1].uv[1] == 1.0f);
    CHECK(quad.vertices[2].uv[0] == 0.0f);
    CHECK(quad.vertices[2].uv[1] == 0.0f);
    CHECK(quad.vertices[3].uv[0] == 1.0f);
    CHECK(quad.vertices[3].uv[1] == 0.0f);
    // The top of the screen (row 0) shows v = 0, the back buffer's first row (D3D row r is surface row r, M17-D4).
    CHECK(quad.vertices[2].position[1] == 1.0f);
    CHECK(quad.vertices[0].position[1] == -1.0f);
    const std::array<uint16_t, 6> indices = {0, 1, 2, 2, 1, 3};
    for (size_t i = 0; i < indices.size(); ++i) CHECK(quad.indices[i] == indices[i]);
}

TEST_CASE("the vertex layout is the present program's: position float4 at 0, uv float2 at 16, stride 32") {
    CHECK(sizeof(m17::PresentVertex) == m17::kPresentVertexStride);
    CHECK(m17::kPresentVertexStride == 32);
    CHECK(offsetof(m17::PresentVertex, position) == 0);
    CHECK(offsetof(m17::PresentVertex, uv) == 16);
}

TEST_CASE("the present's raster state: no depth, no stencil, no cull, fill, the whole 960x544 target") {
    const m17::BoundState state = m17::present_raster_state();
    CHECK(state.depth.func == m17::DepthFunc::Always);
    CHECK_FALSE(state.depth.write);
    CHECK(state.stencil.func == m17::DepthFunc::Always);
    CHECK(state.stencil.fail == m17::StencilOp::Keep);
    CHECK(state.stencil.depth_fail == m17::StencilOp::Keep);
    CHECK(state.stencil.pass == m17::StencilOp::Keep);
    CHECK(state.cull == m17::CullMode::None);
    CHECK(state.polygon == m17::PolygonMode::TriangleFill);
    CHECK(state.fragment_enabled);
    CHECK(state.viewport.x == 0);
    CHECK(state.viewport.y == 0);
    CHECK(state.viewport.width == 960);
    CHECK(state.viewport.height == 544);
    CHECK(state.viewport.min_z == 0);
    CHECK(state.viewport.max_z == 1);
    CHECK_FALSE(state.region_clip.enabled);
}

TEST_CASE("the shadow forgets what the present rebound") {
    m17::StateShadow shadow;
    m17::BoundState bound;
    bound.vertex_program = 7;
    bound.fragment_program = 8;
    bound.stream_base[0] = 100;
    bound.stream_base[1] = 200;
    bound.texture[0] = 5;
    bound.texture[1] = 6;
    bound.vertex_buffer[0] = 300;
    bound.fragment_buffer[0] = 400;
    bound.depth.func = m17::DepthFunc::Less;
    bound.depth.write = true;
    bound.cull = m17::CullMode::Clockwise;
    bound.polygon = m17::PolygonMode::Line;
    m17::Delta delta;
    delta.changed = m17::kAllFields;
    delta.to = bound;
    shadow.apply(delta);
    REQUIRE(shadow.known() == m17::kAllFields);

    shadow.invalidate(m17::present_touched_fields());

    const m17::Field known = shadow.known();
    for (m17::Field field : {m17::Field::VertexProgram, m17::Field::FragmentProgram, m17::Field::Stream0,
                             m17::texture_field(0), m17::Field::Depth, m17::Field::Stencil, m17::Field::Cull,
                             m17::Field::PolygonMode, m17::Field::FragmentEnable, m17::Field::Viewport,
                             m17::Field::RegionClip, m17::Field::VertexDefault, m17::Field::FragmentDefault})
        CHECK_FALSE(any(known & field));
    // The present binds no second stream, no other texture unit and no user uniform buffer.
    CHECK(any(known & m17::Field::Stream1));
    CHECK(any(known & m17::texture_field(1)));
    CHECK(any(known & m17::Field::VertexBuffer0));
    CHECK(any(known & m17::Field::FragmentBuffer0));
}

TEST_CASE("the arena's first block holds the default attribute stream, the present quad and its indices") {
    static_assert(m17::kArenaPrefixBytes == 1024, "spec M17-D9a: under 1 KiB");
    std::vector<uint8_t> block(m17::kArenaPrefixBytes, 0xCD);
    m17::fill_arena_prefix(block.data());

    // The default stream: one float4 per AttribSlot (Position .. PointSize), D3D's defaults (spec M17-D9a).
    auto attribute = [&](size_t slot) {
        std::array<float, 4> value;
        std::memcpy(value.data(), block.data() + m17::kDefaultAttributeOffset + slot * m17::kDefaultAttributeStride,
                    sizeof value);
        return value;
    };
    CHECK(m17::kDefaultAttributeStride == 16);
    CHECK(m17::kDefaultAttributeBytes == 9 * 16);
    CHECK(attribute(0) == std::array<float, 4>{0, 0, 0, 1});   // position
    CHECK(attribute(1) == std::array<float, 4>{0, 0, 0, 0});   // normal
    CHECK(attribute(2) == std::array<float, 4>{1, 1, 1, 1});   // diffuse
    CHECK(attribute(3) == std::array<float, 4>{0, 0, 0, 0});   // specular
    for (size_t slot = 4; slot <= 7; ++slot) CHECK(attribute(slot) == std::array<float, 4>{0, 0, 0, 1});   // tex 0-3
    CHECK(attribute(8) == std::array<float, 4>{1, 0, 0, 1});   // point size 1, as Float1 widened to (x, 0, 0, 1)

    // The present quad and indices, byte for byte.
    const m17::PresentQuad quad = m17::present_quad();
    CHECK(std::memcmp(block.data() + m17::kPresentVertexOffset, quad.vertices, sizeof quad.vertices) == 0);
    CHECK(std::memcmp(block.data() + m17::kPresentIndexOffset, quad.indices, sizeof quad.indices) == 0);

    // Everything is 16-byte aligned (SCE_GXM_TEXTURE_ALIGNMENT, vertex streams) and inside the prefix; the rest of the
    // prefix is zero, so no stale byte of the memblock is left in the first block.
    CHECK(m17::kDefaultAttributeOffset % 16 == 0);
    CHECK(m17::kPresentVertexOffset % 16 == 0);
    CHECK(m17::kPresentIndexOffset % 2 == 0);
    CHECK(m17::kDefaultAttributeOffset + m17::kDefaultAttributeBytes <= m17::kPresentVertexOffset);
    CHECK(m17::kPresentVertexOffset + sizeof quad.vertices <= m17::kPresentIndexOffset);
    CHECK(m17::kPresentIndexOffset + sizeof quad.indices <= m17::kArenaPrefixBytes);
    size_t stray = 0;
    for (uint32_t i = 0; i < m17::kArenaPrefixBytes; ++i) {
        const bool used = (i >= m17::kDefaultAttributeOffset && i < m17::kDefaultAttributeOffset + m17::kDefaultAttributeBytes) ||
                          (i >= m17::kPresentVertexOffset && i < m17::kPresentVertexOffset + sizeof quad.vertices) ||
                          (i >= m17::kPresentIndexOffset && i < m17::kPresentIndexOffset + sizeof quad.indices);
        if (!used && block[i] != 0) ++stray;
    }
    CHECK(stray == 0);
    // The prefix is a multiple of the texture granule, so the arena starts on a granule.
    CHECK(m17::kArenaPrefixBytes % 64 == 0);
}
