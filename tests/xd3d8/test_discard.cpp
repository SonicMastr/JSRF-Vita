// --d3d-discard (spec M18-D1): xd3d8 records no draw and no texture, and nothing the game can see changes. Run b of
// T0b subtracts a discard run's draw phase from a normal one's, which is exact only when the guest runs the same code.
#include <doctest/doctest.h>

#include <cstring>
#include <vector>

#include "d3d_fixture.h"

using namespace xd3d8;

namespace {

struct ColorVertex {
    float x, y, z;
    uint32_t diffuse;
};

// What the game can see after the calls, and what reached the render thread.
struct Outcome {
    std::vector<uint8_t> shadows;   // 0x0019DCE0-0x0019E340
    std::vector<DWORD> results;     // Swap's and the creations' return values
    uint64_t draws_counted = 0;     // DrawCounters, over every kind
    rhi::FrameList frame;           // the frame the first Swap handed over
};

// One frame's worth of the calls a scene makes: a texture, a vertex buffer, every draw kind, then Swap.
Outcome run_scene(bool discard) {
    D3dFixture f;
    set_discard_recording(discard);
    create_jsrf_device();
    Outcome o;
    D3DTexture* tex = nullptr;
    o.results.push_back(DWORD(D3DDevice_CreateTexture(16, 16, 1, 0, 0x06, 0, out(tex))));   // A8R8G8B8, swizzled
    D3DDevice_SetTexture(0, gp(tex));
    const ColorVertex vertices[4] = {{0, 0, 0, 0xFFFFFFFF}, {1, 0, 0, 0xFFFFFFFF}, {0, 1, 0, 0xFFFFFFFF},
                                     {1, 1, 0, 0xFFFFFFFF}};
    D3DVertexBuffer* vb = nullptr;
    o.results.push_back(DWORD(D3DDevice_CreateVertexBuffer(sizeof vertices, 0, 0, 0, out(vb))));
    BYTE* p = nullptr;
    D3DVertexBuffer_Lock(gp(vb), 0, sizeof vertices, out(p), 0);
    std::memcpy(p, vertices, sizeof vertices);
    D3DDevice_SetStreamSource(0, gp(vb), sizeof(ColorVertex));
    D3DDevice_SetVertexShader(0x042);   // XYZ | DIFFUSE
    D3DDevice_Clear(0, nullptr, 0xF1, 0xFF000000, 1.0f, 0);
    const uint16_t indices[6] = {0, 1, 2, 2, 1, 3};
    D3DDevice_DrawVertices(5, 0, 3);
    D3DDevice_DrawIndexedVertices(5, 6, g_as<uint16_t>(indices));
    D3DDevice_DrawVerticesUP(5, 3, g_as<BYTE>(vertices), sizeof(ColorVertex));
    D3DDevice_DrawIndexedVerticesUP(5, 6, g_as<uint16_t>(indices), g_as<BYTE>(vertices), sizeof(ColorVertex));
    D3DDevice_SetVertexShader(0x1C4);
    D3DDevice_Begin(5);
    for (int i = 0; i < 3; ++i) D3DDevice_SetVertexData4f(-1, float(i), 0.0f, 0.5f, 1.0f);
    D3DDevice_End();
    o.results.push_back(D3DDevice_Swap(0));
    const detail::DrawCounters& c = detail::device().draws;
    for (const uint64_t n : c.by_kind) o.draws_counted += n;
    o.shadows = f.d3d_globals;
    REQUIRE(f.frames.pop_wait(o.frame, 0));
    set_discard_recording(false);
    return o;
}

}  // namespace

TEST_CASE("M18-D1: --d3d-discard records no draw or texture and changes nothing the game can see") {
    const Outcome normal = run_scene(false);
    const Outcome discarded = run_scene(true);
    CHECK(discarded.shadows == normal.shadows);     // the shadow globals and dirty bits, byte for byte
    CHECK(discarded.results == normal.results);     // every return value
    CHECK(discarded.draws_counted == normal.draws_counted);
    CHECK(normal.draws_counted == 5);
    // The normal frame drew; the discarded one has the same passes, clear and Present but nothing to draw or upload.
    CHECK(normal.frame.draws().size() >= 4);
    CHECK_FALSE(normal.frame.texture_creates().empty());
    CHECK(discarded.frame.draws().empty());
    CHECK(discarded.frame.texture_creates().empty());
    CHECK(discarded.frame.texture_updates().empty());
    CHECK(discarded.frame.pass_count() == normal.frame.pass_count());
    CHECK(discarded.frame.clears().size() == normal.frame.clears().size());
    CHECK(discarded.frame.frame_number() == normal.frame.frame_number());
    CHECK(rhi::validate(discarded.frame).empty());
}
