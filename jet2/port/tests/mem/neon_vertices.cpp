// The NEON form of the vertex packing gives the same bytes as the portable one (gxm/vertex_layout.h). On the PC this
// builds against tests/mem/neon_shim; tests/mem/device.sh runs it with the real intrinsics.
#include <doctest.h>

#include <cstring>
#include <limits>
#include <vector>

#include "vertex_layout.h"

using namespace jet2gxm;

TEST_CASE("NEON vertex packing equals the portable one, for every stored form and for values no colour has") {
    VertexLayouts layouts;
    // position float3, one float, colour, float2, four shorts (float4), packed normal
    uint8_t types[16] = {};
    types[0] = 0x32;
    types[1] = 0x12;
    types[3] = 0x40;
    types[9] = 0x22;
    types[10] = 0x45;
    types[11] = 0x16;
    const VertexLayout* layout =
        layouts.intern(1u << 0 | 1u << 1 | 1u << 3 | 1u << 9 | 1u << 10 | 1u << 11, types);
    REQUIRE(layout);
    const float specials[] = {0.0f,     -0.0f,  1.0f,   -1.0f,     0.5f,
                              254.5f / 255,     255.4f / 255,     2.0f,      1000.0f,  -7.0f,
                              std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
                              -std::numeric_limits<float>::infinity(), 1e30f, 128 * (1.0f / 255), 0.1f};
    constexpr uint32_t kVertices = 64;
    std::vector<float> vertices(kVertices * layout->source_stride / 4);
    for (size_t i = 0; i < vertices.size(); ++i)
        vertices[i] = i < 256 ? float(i) * (1.0f / 255) : specials[(i * 7) % (sizeof specials / sizeof specials[0])];
    std::vector<uint8_t> plain(kVertices * layout->stride + 8, 0xAB), vectored(plain);
    portable::pack_vertices(*layout, vertices.data(), kVertices, plain.data());
    neon::pack_vertices(*layout, vertices.data(), kVertices, vectored.data());
    CHECK(plain == vectored);
}
