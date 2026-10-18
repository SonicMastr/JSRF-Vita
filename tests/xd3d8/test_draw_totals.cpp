// The draw totals Swap publishes for the scene signature (spec M18-D0): every draw call counted at the call, and the
// guest bytes each recorded draw reads, whatever the renderer then makes of them.
#include <doctest/doctest.h>

#include <cstring>

#include "d3d_fixture.h"

using namespace xd3d8;

namespace {

struct ColorVertex {   // FVF 0x042 (XYZ | DIFFUSE), 16 bytes
    float x, y, z;
    uint32_t diffuse;
};

}  // namespace

TEST_CASE("M18-D0: Swap publishes the frames, draws and run bytes the scene signature reads") {
    D3dFixture f;
    create_jsrf_device();
    const ColorVertex vertices[8] = {};
    D3DVertexBuffer* vb = nullptr;
    REQUIRE(D3DDevice_CreateVertexBuffer(sizeof vertices, 0, 0, 0, out(vb)) == kS_OK);
    BYTE* p = nullptr;
    D3DVertexBuffer_Lock(gp(vb), 0, sizeof vertices, out(p), 0);
    std::memcpy(p, vertices, sizeof vertices);
    D3DDevice_SetStreamSource(0, gp(vb), sizeof(ColorVertex));
    D3DDevice_SetVertexShader(0x042);
    const DrawTotals before = published_draw_totals();
    D3DDevice_DrawVertices(5, 2, 3);   // vertices 2-4: 3 x 16 bytes
    const uint16_t indices[6] = {0, 5, 1, 1, 5, 2};
    D3DDevice_DrawIndexedVertices(5, 6, g_as<uint16_t>(indices));   // vertices 0-5 (6 x 16) and 6 indices (12)
    D3DDevice_DrawVertices(42, 0, 3);   // not a primitive: refused before it is counted
    const DrawTotals not_yet = published_draw_totals();
    CHECK(not_yet.draws == before.draws);   // nothing is published before Swap (these are an earlier device's)
    CHECK(not_yet.frames == before.frames);
    D3DDevice_Swap(0);
    // The device's totals since it was created: this test's draws.
    const DrawTotals after = published_draw_totals();
    CHECK(after.frames == 1);
    CHECK(after.draws == 2);
    CHECK(after.run_bytes == 3 * 16 + 6 * 16 + 6 * 2);
    CHECK_FALSE(after.discarded);
}
