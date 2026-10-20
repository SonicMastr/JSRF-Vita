// D3D draws recorded as self-contained rhi draws (spec M3b §4.3 "Vertex path", §4.6, M3b-D5, M3b-D9; rulings R1, R5,
// R7). Every expected clip-space value is worked out in test_vertex_path.cpp's xyzrhw_to_clip case.
#include <doctest/doctest.h>

#include <cstring>
#include <vector>

#include "d3d_fixture.h"
#include "draw_state.h"
#include "frame_builder.h"
#include "vertex_path.h"

using namespace xd3d8;

namespace {

// FVF 0x1C4 (XYZRHW | DIFFUSE | SPECULAR | TEX1), 32 bytes: the logos' vertex (survey §2.1).
struct RhwVertex {
    float x, y, z, rhw;
    uint32_t diffuse, specular;
    float u, v;
};
static_assert(sizeof(RhwVertex) == 32);

// FVF 0x042 (XYZ | DIFFUSE), 16 bytes: the shadow volumes' vertex.
struct ColorVertex {
    float x, y, z;
    uint32_t diffuse;
};

// FVF 0x142 (XYZ | DIFFUSE | TEX1), 24 bytes: the sparkles' quad-list vertex.
struct ColorUvVertex {
    float x, y, z;
    uint32_t diffuse;
    float u, v;
};

// A vertex buffer holding `vertices`, bound as stream 0 with their size as the stride.
template <typename V, size_t N>
void bind_stream(const V (&vertices)[N]) {
    D3DVertexBuffer* vb = nullptr;
    REQUIRE(D3DDevice_CreateVertexBuffer(sizeof vertices, 0, 0, 0, out(vb)) == kS_OK);
    BYTE* p = nullptr;
    D3DVertexBuffer_Lock(gp(vb), 0, sizeof vertices, out(p), 0);
    std::memcpy(p, vertices, sizeof vertices);
    D3DDevice_SetStreamSource(0, gp(vb), sizeof(V));
    D3DResource_Release(resource(vb));   // the stream's internal reference keeps it
}

const rhi::DrawCall& only_draw() {
    const rhi::FrameList& frame = detail::frame();
    REQUIRE(frame.draws().size() == 1);
    return frame.draws()[0];
}

detail::ClipVertex clip_vertex(const rhi::DrawCall& c, uint32_t i) {
    detail::ClipVertex v;
    std::memcpy(&v, detail::frame().arena().data() + c.vertices.offset + i * sizeof v, sizeof v);
    return v;
}

std::vector<uint16_t> indices_of(const rhi::DrawCall& c) {
    std::vector<uint16_t> out(c.indices.size / 2);
    std::memcpy(out.data(), detail::frame().arena().data() + c.indices.offset, c.indices.size);
    return out;
}

// The logo quad: corners (0, 0), (639.46875, 0), (0, 479.46875), (639.46875, 479.46875). + 0.53125 and the 1/16 snap
// (R7) put 0 on 0.5, the first pixel centre, and 639.46875 / 479.46875 on the window's right and bottom edges.
// Vertex 0's diffuse 0x80FF4020 is A 0x80, R 0xFF, G 0x40, B 0x20.
const RhwVertex kLogoQuad[4] = {
    {0.0f, 0.0f, 0.5f, 1.0f, 0x80FF4020, 0, 0.25f, 0.75f},
    {639.46875f, 0.0f, 0.5f, 1.0f, 0xFFFFFFFF, 0, 1.0f, 0.0f},
    {0.0f, 479.46875f, 0.5f, 1.0f, 0xFFFFFFFF, 0, 0.0f, 1.0f},
    {639.46875f, 479.46875f, 0.5f, 1.0f, 0xFFFFFFFF, 0, 1.0f, 1.0f},
};

// Render-state set RS 1 of the logos (survey §4): SRCALPHA / INVSRCALPHA, alpha test GREATER 0.
void logo_render_states(D3dFixture& f) {
    f.set_render_state(59, 1);       // ALPHABLENDENABLE
    f.set_render_state(62, 0x302);   // SRCBLEND SRCALPHA
    f.set_render_state(63, 0x303);   // DESTBLEND INVSRCALPHA
    f.set_render_state(60, 1);       // ALPHATESTENABLE
    f.set_render_state(58, 0x204);   // ALPHAFUNC GREATER
}

// Stage 0 MODULATE(TEXTURE, DIFFUSE) for colour and alpha (survey §5, TS 1).
void logo_stage(D3dFixture& f) {
    f.set_stage_state(0, 12, 4);
    f.set_stage_state(0, 14, 2);
    f.set_stage_state(0, 15, 0);
    f.set_stage_state(0, 16, 4);
    f.set_stage_state(0, 18, 2);
    f.set_stage_state(0, 19, 0);
}

}  // namespace

TEST_CASE("an XYZRHW indexed triangle list (the logos) becomes one pre-transformed draw in clip space") {
    D3dFixture f;
    create_jsrf_device();
    bind_stream(kLogoQuad);
    D3DDevice_SetVertexShader(0x1C4);
    logo_render_states(f);
    const uint16_t indices[6] = {0, 1, 2, 2, 1, 3};
    D3DDevice_DrawIndexedVertices(5, 6, g_as<uint16_t>(indices));
    const rhi::DrawCall& c = only_draw();
    CHECK(c.program.vertex == rhi::VertexMode::PreTransformed);
    CHECK_FALSE(c.program.lighting);
    CHECK(c.layout == detail::clip_vertex_layout());
    CHECK(c.prim == rhi::Prim::TriangleList);
    CHECK(c.first == 0);
    CHECK(c.count == 6);
    CHECK(c.vertices.size == 4 * sizeof(detail::ClipVertex));
    CHECK(indices_of(c) == std::vector<uint16_t>{0, 1, 2, 2, 1, 3});
    CHECK(c.viewport.x == 0.0f);
    CHECK(c.viewport.width == 640.0f);
    CHECK(c.viewport.height == 480.0f);
    CHECK(c.viewport.min_z == 0.0f);
    CHECK(c.viewport.max_z == 1.0f);
    CHECK(c.pipeline.src == rhi::BlendFactor::SrcAlpha);
    CHECK(c.pipeline.dst == rhi::BlendFactor::OneMinusSrcAlpha);
    CHECK(c.program.alpha_test == rhi::CompareFunc::Greater);
    const detail::ClipVertex v0 = clip_vertex(c, 0);
    CHECK(v0.position[0] == doctest::Approx(-0.9984375));       // w = 1, so clip = ndc; 0.53125 snaps to 0.5
    CHECK(v0.position[1] == doctest::Approx(0.997916666667));
    CHECK(v0.position[2] == doctest::Approx(0.5f));
    CHECK(v0.position[3] == 1.0f);
    CHECK(v0.diffuse[0] == doctest::Approx(1.0f));               // R 0xFF
    CHECK(v0.diffuse[1] == doctest::Approx(0x40 / 255.0f));
    CHECK(v0.diffuse[2] == doctest::Approx(0x20 / 255.0f));
    CHECK(v0.diffuse[3] == doctest::Approx(0x80 / 255.0f));
    CHECK(v0.specular[3] == 0.0f);
    CHECK(v0.uv[0][0] == 0.25f);                                   // stage 0 reads set 0 (TEXCOORDINDEX 0)
    CHECK(v0.uv[0][1] == 0.75f);
    CHECK(v0.uv[0][2] == 0.0f);                                    // a 2-float set reads (u, v, 0, 1)
    CHECK(v0.uv[0][3] == 1.0f);
    CHECK(v0.uv[1][0] == 0.0f);                                    // stage 1 reads set 1, which TEX1 lacks
    CHECK(v0.uv[3][3] == 1.0f);                                    // so do stages 2 and 3: (0, 0, 0, 1)
    const detail::ClipVertex v3 = clip_vertex(c, 3);
    CHECK(v3.position[0] == doctest::Approx(1.0f));
    CHECK(v3.position[1] == doctest::Approx(-1.0f));
    CHECK(detail::device().stats.executed == 1);
    // The frame with the draw is valid rhi.
    D3DDevice_Swap(0);
    rhi::FrameList presented;
    REQUIRE(f.frames.pop_wait(presented, 0));
    CHECK(rhi::validate(presented).empty());
}

TEST_CASE("a draw binds the textures its keyed stages read, with their samplers") {
    D3dFixture f;
    create_jsrf_device();
    bind_stream(kLogoQuad);
    D3DDevice_SetVertexShader(0x1C4);
    logo_stage(f);
    D3DTexture* tex = nullptr;
    REQUIRE(D3DDevice_CreateTexture(64, 64, 1, 0, 0x0C, 0, out(tex)) == kS_OK);
    D3DDevice_SetTexture(0, gp(tex));
    D3DDevice_DrawVertices(6, 0, 4);
    const rhi::DrawCall& c = only_draw();
    CHECK(c.prim == rhi::Prim::TriangleStrip);
    CHECK(c.indices.size == 0);
    CHECK(c.textures[0].texture == 1);                 // the cache's first id
    CHECK(c.textures[0].sampler == detail::sampler(detail::device(), 0));
    CHECK(c.textures[1].texture == 0);                 // stage 1 is not keyed
    CHECK(detail::frame().texture_creates().size() == 1);
    D3DDevice_SetTexture(0, nullptr);
    D3DResource_Release(resource(tex));
}

TEST_CASE("an indexed fixed-function draw copies only the vertices it reads and rebases its indices") {
    D3dFixture f;
    create_jsrf_device();
    ColorVertex vertices[10];
    for (uint32_t k = 0; k < 10; ++k) vertices[k] = {float(k), 0.0f, 0.0f, 0xFF000000u | k};
    bind_stream(vertices);
    D3DDevice_SetVertexShader(0x042);
    D3DDevice_SetIndices(nullptr, 4);   // base vertex 4
    // Indices {2, 5, 3} + base 4 read vertices 6, 9 and 7: the copied range is 6..9, rebased to {0, 3, 1}.
    const uint16_t indices[3] = {2, 5, 3};
    D3DDevice_DrawIndexedVertices(5, 3, g_as<uint16_t>(indices));
    const rhi::DrawCall& c = only_draw();
    CHECK(c.program.vertex == rhi::VertexMode::FixedFunction);
    rhi::VertexLayout expected;
    REQUIRE(detail::fvf_layout(0x042, expected));
    CHECK(c.layout == expected);
    REQUIRE(c.vertices.size == 4 * sizeof(ColorVertex));
    CHECK(std::memcmp(detail::frame().arena().data() + c.vertices.offset, &vertices[6], 4 * sizeof(ColorVertex)) == 0);
    CHECK(indices_of(c) == std::vector<uint16_t>{0, 3, 1});
    CHECK(c.count == 3);
    // The recorder gives the largest index it wrote with the draw, which validate compares instead of reading them back.
    CHECK(detail::frame().largest_index(0) == 3);
}

// Spec M18-D4.15: the title's stencil shadow volume (frame 1300 draws 482-513): FVF 0x042, blend ZERO/ONE, alpha
// test GREATER 0, stage 0 SELECTARG1 DIFFUSE for colour and alpha. The back proves the diffuse alpha from the bytes it
// records: 255 at every vertex certifies the alpha test, and one vertex at 254 refuses it.
TEST_CASE("M18-D4.15: a shadow volume whose D3DCOLOR alpha is 255 at every vertex carries the producer's proof") {
    for (const uint32_t last_alpha : {0xFFu, 0xFEu}) {
        CAPTURE(last_alpha);
        D3dFixture f;
        create_jsrf_device();
        ColorVertex vertices[4];
        for (uint32_t k = 0; k < 4; ++k) vertices[k] = {float(k), 1.0f, 2.0f, 0xFF000000u};
        vertices[3].diffuse = last_alpha << 24;
        bind_stream(vertices);
        D3DDevice_SetVertexShader(0x042);
        f.set_render_state(59, 1);       // ALPHABLENDENABLE
        f.set_render_state(62, 0);       // SRCBLEND ZERO
        f.set_render_state(63, 1);       // DESTBLEND ONE
        f.set_render_state(60, 1);       // ALPHATESTENABLE
        f.set_render_state(58, 0x204);   // ALPHAFUNC GREATER
        f.set_render_state(61, 0);       // ALPHAREF 0
        f.set_stage_state(0, 12, 2);     // COLOROP SELECTARG1
        f.set_stage_state(0, 14, 0);     // COLORARG1 DIFFUSE
        f.set_stage_state(0, 16, 2);     // ALPHAOP SELECTARG1
        f.set_stage_state(0, 18, 0);     // ALPHAARG1 DIFFUSE
        D3DDevice_DrawVertices(6, 0, 4);   // a triangle strip (D3DPT_TRIANGLESTRIP 6)
        const rhi::DrawCall& c = only_draw();
        REQUIRE(c.program.vertex == rhi::VertexMode::FixedFunction);
        REQUIRE(c.program.alpha_test == rhi::CompareFunc::Greater);
        REQUIRE(c.program.stages[0].alpha_op == rhi::StageOp::SelectArg1);
        REQUIRE(c.program.stages[0].alpha_arg1 == rhi::StageArg::Diffuse);
        CHECK(c.diffuse_alpha_one == (last_alpha == 0xFF));
    }
}

TEST_CASE("indexed recording owns the full input across chunk boundaries and incomplete triangles") {
    D3dFixture f;
    create_jsrf_device();
    const ColorVertex vertices[4] = {};
    bind_stream(vertices);
    D3DDevice_SetVertexShader(0x042);
    for (const uint16_t base : {uint16_t(0), uint16_t(1)}) {
        for (const uint32_t count : {3u, 4u, 5u, 511u, 512u, 513u, 514u, 1023u, 1024u, 1025u}) {
            CAPTURE(base);
            CAPTURE(count);
            auto* source = static_cast<uint16_t*>(f.block.bytes(count * sizeof(uint16_t)));
            std::vector<uint16_t> expected(count);
            for (uint32_t k = 0; k < count; ++k) {
                expected[k] = uint16_t(k % 3);
                source[k] = uint16_t(base + expected[k]);
            }
            D3DDevice_DrawIndexedVertices(5, count, gp(static_cast<const uint16_t*>(source)));
            const rhi::DrawCall draw = detail::frame().draws().back();
            // Spec M3b §4.3: primitive consumption trims the draw count, while the owned input keeps all elements.
            CHECK(draw.count == count - count % 3);
            CHECK(draw.indices.size == count * sizeof(uint16_t));
            CHECK(draw.indices.offset % 4 == 0);
            CHECK(indices_of(draw) == expected);
            std::memset(source, 0xFF, count * sizeof(uint16_t));
            CHECK(indices_of(draw) == expected);
        }
    }
}

TEST_CASE("a fixed-function draw carries WORLD x VIEW x PROJECTION and the D3D viewport") {
    D3dFixture f;
    create_jsrf_device();
    const ColorVertex tri[3] = {{0, 0, 0, 0}, {1, 0, 0, 0}, {0, 1, 0, 0}};
    bind_stream(tri);
    D3DDevice_SetVertexShader(0x042);
    // WORLD translates x by 10, VIEW translates y by 3, PROJECTION scales x, y, z by 2 (row vectors, translation in
    // row 3). WORLD x VIEW has row 3 = (10, 3, 0, 1); times PROJECTION: (20, 6, 0, 1). The reverse order would give
    // row 3 = (10, 3, 0, 1), so the product's order is checked.
    D3DMATRIX world{}, view{}, projection{};
    for (int i = 0; i < 4; ++i) world.m[i][i] = view.m[i][i] = 1.0f;
    world.m[3][0] = 10.0f;
    view.m[3][1] = 3.0f;
    projection.m[0][0] = projection.m[1][1] = projection.m[2][2] = 2.0f;
    projection.m[3][3] = 1.0f;
    D3DDevice_SetTransform(6, g(&world));
    D3DDevice_SetTransform(0, g(&view));
    D3DDevice_SetTransform(1, g(&projection));
    const D3DVIEWPORT8 vp{0, 0, 320, 240, 0.0f, 1.0f};
    D3DDevice_SetViewport(g(&vp));
    D3DDevice_DrawVertices(5, 0, 3);
    const rhi::DrawCall& c = only_draw();
    const float* m = c.vertex_uniforms.world_view_proj;
    CHECK(m[0] == 2.0f);
    CHECK(m[5] == 2.0f);
    CHECK(m[10] == 2.0f);
    CHECK(m[12] == 20.0f);
    CHECK(m[13] == 6.0f);
    CHECK(m[14] == 0.0f);
    CHECK(m[15] == 1.0f);
    CHECK(m[1] == 0.0f);
    CHECK(c.viewport.x == 0.53125f);       // the D3D viewport shifted by the screen-space offset (ruling R7)
    CHECK(c.viewport.y == 0.53125f);
    CHECK(c.viewport.width == 320.0f);
    CHECK(c.viewport.height == 240.0f);
    CHECK_FALSE(c.program.lighting);       // Task 10 adds lighting
    CHECK_FALSE(c.program.tex_matrix[0]);
}

TEST_CASE("fixed-function draws read each stage's TEXCOORDINDEX set") {
    D3dFixture f;
    create_jsrf_device();
    struct CityVertex { float x, y, z, u0, v0, u1, v1; };   // FVF 0x202, 28 bytes
    const CityVertex tri[3] = {};
    bind_stream(tri);
    D3DDevice_SetVertexShader(0x202);
    // Stage 1 must be active for its coordinates to matter (ruling R8): SELECTARG1(DIFFUSE) needs no texture. Its
    // default COLOROP is DISABLE (facts §5), which would end the chain at stage 0.
    f.set_stage_state(1, 12, 2);   // COLOROP SELECTARG1
    f.set_stage_state(1, 14, 0);   // COLORARG1 DIFFUSE
    D3DDevice_DrawVertices(5, 0, 3);
    CHECK(only_draw().program.tex_source[0] == rhi::TexSource::UV0);   // defaults: TEXCOORDINDEX = stage
    CHECK(only_draw().program.tex_source[1] == rhi::TexSource::UV1);
    D3DDevice_SetTextureState_TexCoordIndex(0, 1);
    D3DDevice_DrawVertices(5, 0, 3);
    CHECK(detail::frame().draws()[1].program.tex_source[0] == rhi::TexSource::UV1);
}

TEST_CASE("a long indexed draw rebases every one of its indices") {
    // More indices than the recorder rebases in one go, so the whole list must come through in order.
    D3dFixture f;
    create_jsrf_device();
    static ColorVertex vertices[600];
    bind_stream(vertices);
    D3DDevice_SetVertexShader(0x042);
    D3DDevice_SetIndices(nullptr, 0);
    std::vector<uint16_t> indices(3000);
    for (size_t k = 0; k < indices.size(); ++k) indices[k] = uint16_t(100 + (k * 7) % 450);   // 100..549
    D3DDevice_DrawIndexedVertices(5, UINT(indices.size()), g(indices.data(), indices.size()));
    const rhi::DrawCall& c = only_draw();
    CHECK(c.vertices.size == 450 * sizeof(ColorVertex));   // vertices 100..549
    const std::vector<uint16_t> recorded = indices_of(c);
    REQUIRE(recorded.size() == indices.size());
    for (size_t k = 0; k < indices.size(); ++k) REQUIRE(recorded[k] == indices[k] - 100);
    CHECK(c.count == 3000);
}

TEST_CASE("an indexed triangle fan rebases its indices, then becomes a triangle list") {
    D3dFixture f;
    create_jsrf_device();
    ColorVertex vertices[10] = {};
    bind_stream(vertices);
    D3DDevice_SetVertexShader(0x042);
    D3DDevice_SetIndices(nullptr, 2);   // base vertex 2
    // Indices {5, 3, 4, 6} + base 2 read vertices 7, 5, 6, 8: the copied range is 5..8, rebased to {2, 0, 1, 3};
    // the fan (0, 1, 2), (0, 2, 3) over them is {2, 0, 1, 2, 1, 3}.
    const uint16_t indices[4] = {5, 3, 4, 6};
    D3DDevice_DrawIndexedVertices(7, 4, g_as<uint16_t>(indices));
    const rhi::DrawCall& c = only_draw();
    CHECK(c.vertices.size == 4 * sizeof(ColorVertex));
    CHECK(indices_of(c) == std::vector<uint16_t>{2, 0, 1, 2, 1, 3});
    CHECK(c.count == 6);
}

TEST_CASE("a quad list (prim 8) becomes an indexed triangle list") {
    D3dFixture f;
    create_jsrf_device();
    ColorUvVertex quads[8] = {};
    bind_stream(quads);
    D3DDevice_SetVertexShader(0x142);
    D3DDevice_DrawVertices(8, 0, 8);
    const rhi::DrawCall& c = only_draw();
    CHECK(c.prim == rhi::Prim::TriangleList);
    CHECK(c.count == 12);
    CHECK(c.vertices.size == 8 * sizeof(ColorUvVertex));
    CHECK(indices_of(c) == std::vector<uint16_t>{0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7});
}

TEST_CASE("a triangle fan (prim 7) becomes an indexed triangle list") {
    D3dFixture f;
    create_jsrf_device();
    ColorVertex fan[5] = {};
    bind_stream(fan);
    D3DDevice_SetVertexShader(0x042);
    D3DDevice_DrawVertices(7, 0, 5);
    CHECK(indices_of(only_draw()) == std::vector<uint16_t>{0, 1, 2, 0, 2, 3, 0, 3, 4});
}

TEST_CASE("NV2A line loops close their indexed and non-indexed boundary") {
    D3dFixture f;
    create_jsrf_device();
    ColorVertex vertices[8] = {};
    bind_stream(vertices);
    D3DDevice_SetVertexShader(0x042);
    D3DDevice_DrawVertices(3, 2, 4);
    REQUIRE(detail::frame().draws().size() == 1);
    const auto& first = only_draw();
    CHECK(first.prim == rhi::Prim::LineStrip);
    CHECK(first.count == 5);
    CHECK(indices_of(first) == std::vector<uint16_t>{0, 1, 2, 3, 0});
    const uint16_t indices[] = {6, 2, 5, 3};
    D3DDevice_DrawIndexedVertices(3, 4, g_as<uint16_t>(indices));
    CHECK(indices_of(detail::frame().draws().back()) == std::vector<uint16_t>{4, 0, 3, 1, 4});
    D3DDevice_Swap(0);
    rhi::FrameList presented;
    REQUIRE(f.frames.pop_wait(presented, 0));
    CHECK(rhi::validate(presented).empty());
}

TEST_CASE("NV2A quad strips keep paired winding and ignore a trailing vertex") {
    D3dFixture f;
    create_jsrf_device();
    ColorVertex vertices[8] = {};
    bind_stream(vertices);
    D3DDevice_SetVertexShader(0x042);
    D3DDevice_DrawVertices(9, 0, 7);
    REQUIRE(detail::frame().draws().size() == 1);
    CHECK(indices_of(only_draw()) == std::vector<uint16_t>{0, 1, 3, 0, 3, 2, 2, 3, 5, 2, 5, 4});
    const uint16_t indices[] = {7, 2, 6, 3, 5, 4, 1};
    D3DDevice_DrawIndexedVertices(9, 7, g_as<uint16_t>(indices));
    CHECK(indices_of(detail::frame().draws().back()) == std::vector<uint16_t>{6, 1, 2, 6, 2, 5, 5, 2, 3, 5, 3, 4});
}

TEST_CASE("NV2A convex polygons preserve their boundary as a triangle fan") {
    D3dFixture f;
    create_jsrf_device();
    ColorVertex vertices[8] = {};
    bind_stream(vertices);
    D3DDevice_SetVertexShader(0x042);
    D3DDevice_DrawVertices(10, 0, 5);
    REQUIRE(detail::frame().draws().size() == 1);
    CHECK(indices_of(only_draw()) == std::vector<uint16_t>{0, 1, 2, 0, 2, 3, 0, 3, 4});
    const uint16_t indices[] = {7, 2, 6, 3, 5};
    D3DDevice_DrawIndexedVertices(10, 5, g_as<uint16_t>(indices));
    CHECK(indices_of(detail::frame().draws().back()) == std::vector<uint16_t>{5, 0, 4, 5, 4, 1, 5, 1, 3});
}

TEST_CASE("NV2A converted indexed loops do not truncate input positions above U16") {
    D3dFixture f;
    create_jsrf_device();
    ColorVertex vertices[2] = {};
    bind_stream(vertices);
    D3DDevice_SetVertexShader(0x042);
    std::vector<uint16_t> indices(65537, 0);
    indices.back() = 1;
    D3DDevice_DrawIndexedVertices(3, UINT(indices.size()), g(indices.data(), indices.size()));
    REQUIRE(detail::frame().draws().size() == 1);
    const auto recorded = indices_of(only_draw());
    REQUIRE(recorded.size() == 65538);
    CHECK(recorded[65536] == 1);
    CHECK(recorded.back() == 0);
}

TEST_CASE("NV2A new primitive conversions reject unrepresented raster states") {
    D3dFixture f;
    create_jsrf_device();
    ColorVertex vertices[4] = {};
    bind_stream(vertices);
    D3DDevice_SetVertexShader(0x042);
    // Facts §5/§7: SHADEMODE slot66, FILLMODE120, BACKFILLMODE121.
    f.set_render_state(66, 0x1D00);
    for (DWORD primitive : {DWORD(3), DWORD(9), DWORD(10)}) D3DDevice_DrawVertices(primitive, 0, 4);
    f.set_render_state(66, 0x1D01);
    f.set_render_state(120, 0x1B01);
    D3DDevice_DrawVertices(9, 0, 4);
    f.set_render_state(120, 0x1B02);
    f.set_render_state(121, 0x1B00);
    D3DDevice_DrawVertices(10, 0, 4);
    CHECK(detail::frame().draws().empty());
    CHECK(detail::device().stats.skipped[size_t(detail::SkipReason::State)] == 5);
    CHECK(detail::device().stats.skipped[size_t(detail::SkipReason::Prim)] == 0);
}

TEST_CASE("NV2A new primitive conversions retain UP and immediate ownership") {
    D3dFixture f;
    create_jsrf_device();
    const uint16_t source_indices[] = {5, 1, 4, 2};
    ColorVertex vertices[6] = {};
    D3DDevice_SetVertexShader(0x042);
    for (const DWORD primitive : {DWORD(3), DWORD(9), DWORD(10)}) {
        D3DDevice_DrawIndexedVerticesUP(primitive, 4, g_as<uint16_t>(source_indices), g_as<BYTE>(vertices), sizeof(ColorVertex));
        REQUIRE(detail::frame().draws().size() >= 1);
        const auto& draw = detail::frame().draws().back();
        const auto expected = primitive == 3 ? std::vector<uint16_t>{4, 0, 3, 1, 4} :
            primitive == 9 ? std::vector<uint16_t>{4, 0, 1, 4, 1, 3} : std::vector<uint16_t>{4, 0, 3, 4, 3, 1};
        CHECK(indices_of(draw) == expected);
    }
    D3DDevice_SetVertexShader(0x1C4);
    for (const DWORD primitive : {DWORD(3), DWORD(9), DWORD(10)}) {
        D3DDevice_Begin(primitive);
        for (int i = 0; i < 4; ++i) D3DDevice_SetVertexData4f(-1, float(i), 0, 0.5f, 1);
        D3DDevice_End();
        const auto& draw = detail::frame().draws().back();
        CHECK(draw.program.vertex == rhi::VertexMode::PreTransformed);
        CHECK(indices_of(draw) == (primitive == 3 ? std::vector<uint16_t>{0, 1, 2, 3, 0} :
            primitive == 9 ? std::vector<uint16_t>{0, 1, 3, 0, 3, 2} : std::vector<uint16_t>{0, 1, 2, 0, 2, 3}));
    }
    D3DDevice_Swap(0);
    rhi::FrameList presented;
    REQUIRE(f.frames.pop_wait(presented, 0));
    CHECK(rhi::validate(presented).empty());
}

TEST_CASE("NV2A new primitive conversions discard incomplete inputs without skips") {
    D3dFixture f;
    create_jsrf_device();
    ColorVertex vertices[4] = {};
    bind_stream(vertices);
    D3DDevice_SetVertexShader(0x042);
    D3DDevice_DrawVertices(3, 0, 1);
    D3DDevice_DrawVertices(9, 0, 3);
    D3DDevice_DrawVertices(10, 0, 2);
    CHECK(detail::frame().draws().empty());
    CHECK(detail::device().stats.executed == 0);
    for (const auto skipped : detail::device().stats.skipped) CHECK(skipped == 0);
}

TEST_CASE("draws the design cannot render are skipped, counted by reason and warned once") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    const ColorVertex quad[4] = {};
    bind_stream(quad);
    D3DDevice_SetVertexShader(0x042);
    D3DDevice_DrawVertices(11, 0, 4);                    // outside NV097's 1..10: prim
    f.set_render_state(62, 0x8001);                       // SRCBLEND CONSTANTCOLOR: state
    D3DDevice_DrawVertices(5, 0, 3);
    f.set_render_state(62, 1);
    // Index 1000 at stride 16 reads up to byte 16016; the 64-byte buffer's allocation is one 4096-byte page: range.
    const uint16_t wild[3] = {0, 1, 1000};
    D3DDevice_DrawIndexedVertices(5, 3, g_as<uint16_t>(wild));
    D3DDevice_SetVertexShader(0x2042);                    // an unknown FVF bit: fvf
    D3DDevice_DrawVertices(5, 0, 3);
    // A vertex-shader handle (bit 0) xd3d8 never issued: vsh now, and still vsh once vertex programs are drawn.
    D3DDevice_SetVertexShader(0x00000001 | 0x1000);
    D3DDevice_DrawVertices(5, 0, 3);
    D3DDevice_SetVertexShader(0x042);
    D3DDevice_SetStreamSource(0, nullptr, 0);             // no vertex buffer: range
    D3DDevice_DrawVertices(5, 0, 3);
    const detail::DrawStats& s = detail::device().stats;
    CHECK(s.executed == 0);
    CHECK(s.skipped[size_t(detail::SkipReason::Prim)] == 0); // invalid topology is rejected before recording
    CHECK(s.skipped[size_t(detail::SkipReason::State)] == 1);
    CHECK(s.skipped[size_t(detail::SkipReason::Range)] == 2);
    CHECK(s.skipped[size_t(detail::SkipReason::Fvf)] == 1);
    CHECK(s.skipped[size_t(detail::SkipReason::Vsh)] == 1);
    CHECK(detail::frame().draws().empty());
    CHECK(count_log_lines_starting_with("D3DDevice_DrawVertices: unknown primitive type") == 1);
    CHECK(count_log_lines_starting_with("render state SRCBLEND") == 1);
    CHECK(count_log_lines_starting_with("draw: vertices outside") == 1);   // two range skips, one warning
    CHECK(count_log_lines_starting_with("fvf_layout") == 1);
    CHECK(count_log_lines_starting_with("draw: a vertex-program draw") == 1);
}

TEST_CASE("Begin/End with FVF 0x1C4 (the stencil darkening quad) draws its emitted vertices") {
    D3dFixture f;
    create_jsrf_device();
    D3DDevice_SetVertexShader(0x1C4);
    // The title's Begin(6)/End (survey §2.2, facts §8 item 9): diffuse and specular once, then per corner a
    // TEXCOORD0 and a VERTEX (x, y, z 0.5, rhw 0.5), which emits the vertex.
    D3DDevice_Begin(6);
    D3DDevice_SetVertexData4f(3, 0.0f, 0.0f, 0.0f, 0.498f);
    D3DDevice_SetVertexData4f(4, 0.0f, 0.0f, 0.0f, 0.0f);
    const float corners[4][2] = {{0, 0}, {640, 0}, {0, 480}, {640, 480}};
    for (const auto& xy : corners) {
        D3DDevice_SetVertexData2f(9, xy[0] / 640.0f, xy[1] / 480.0f);
        D3DDevice_SetVertexData4f(-1, xy[0], xy[1], 0.5f, 0.5f);
    }
    D3DDevice_End();
    const rhi::DrawCall& c = only_draw();
    CHECK(c.prim == rhi::Prim::TriangleStrip);
    CHECK(c.count == 4);
    CHECK(c.program.vertex == rhi::VertexMode::PreTransformed);
    const detail::ClipVertex v1 = clip_vertex(c, 1);
    // (640, 0), rhw 0.5: w = 2; x_hw = 640.53125 snaps to 640.5, y_hw = 0.53125 to 0.5 (1/16 grid);
    // ndc.x = 2 * 640.5 / 640 - 1 = 1.0015625; ndc.y = 1 - 2 * 0.5 / 480 = 0.997916666667.
    CHECK(v1.position[0] == doctest::Approx(2.003125));
    CHECK(v1.position[1] == doctest::Approx(1.995833333333));
    CHECK(v1.position[2] == doctest::Approx(1.0f));
    CHECK(v1.position[3] == 2.0f);
    CHECK(v1.diffuse[0] == 0.0f);                         // the floats as given, (r, g, b, a)
    CHECK(v1.diffuse[3] == doctest::Approx(0.498f));
    CHECK(v1.uv[0][0] == 1.0f);
    CHECK(v1.uv[0][1] == 0.0f);
    CHECK(detail::device().draws.by_kind[detail::kDrawBeginEnd] == 1);
}

TEST_CASE("DrawVerticesUP draws the vertices the call hands over") {
    D3dFixture f;
    create_jsrf_device();
    D3DDevice_SetVertexShader(0x1C4);
    D3DDevice_DrawVerticesUP(6, 4, g_as<BYTE>(kLogoQuad), sizeof(RhwVertex));
    const rhi::DrawCall& c = only_draw();
    CHECK(c.count == 4);
    CHECK(clip_vertex(c, 3).position[0] == doctest::Approx(1.0f));
}

TEST_CASE("M18-D4.1: a vertex buffer made again at a freed one's address is bounded by its own size") {
    // The draws remember MmQueryAllocationSize's answer for a buffer with the arena's block generation (device.h
    // AllocationSizes): a buffer of two pages freed and one of one page made at the same Data must be read as one page.
    D3dFixture f;
    create_jsrf_device();
    D3DDevice_SetVertexShader(0x042);
    auto make_buffer = [](UINT bytes) {
        D3DVertexBuffer* vb = nullptr;
        REQUIRE(D3DDevice_CreateVertexBuffer(bytes, 0, 0, 0, out(vb)) == kS_OK);
        D3DDevice_SetStreamSource(0, gp(vb), sizeof(ColorVertex));
        D3DResource_Release(resource(vb));   // the stream's internal reference keeps it
        return vb->Data;
    };
    const DWORD first = make_buffer(8192);
    D3DDevice_DrawVertices(5, 500, 3);       // vertices 500-502: bytes 8000-8047 of 8192
    D3DDevice_DrawVertices(5, 500, 3);       // the same buffer again: the remembered size
    CHECK(detail::device().stats.executed == 2);
    D3DDevice_SetStreamSource(0, nullptr, 0);   // its last reference: the two pages are freed
    const DWORD second = make_buffer(4096);
    REQUIRE(second == first);                // first fit: the freed pages' address
    D3DDevice_DrawVertices(5, 500, 3);       // bytes 8000-8047 of 4096: range
    D3DDevice_DrawVertices(5, 200, 3);       // bytes 3200-3247: in range
    CHECK(detail::device().stats.executed == 3);
    CHECK(detail::device().stats.skipped[size_t(detail::SkipReason::Range)] == 1);
}

TEST_CASE("Swap logs the d3d: draws line every 600th presented frame, then counts afresh") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    D3DPRESENT_PARAMETERS p = jsrf_present_parameters();
    p.FullScreen_PresentationInterval = kPresentIntervalImmediate;   // no vblank wait: 600 Swaps in a moment
    xmem::GuestAddr device = 0;
    REQUIRE(Direct3D_CreateDevice(0, 1, 0, 0x40, g(&p), g(&device)) == kS_OK);
    const ColorVertex tri[3] = {};
    bind_stream(tri);
    D3DDevice_SetVertexShader(0x042);
    D3DDevice_DrawVertices(5, 0, 3);                      // executed
    D3DDevice_SetVertexShader(0x00000001 | 0x1000);       // a handle xd3d8 never issued: still a vertex program, vsh
    D3DDevice_DrawVertices(5, 0, 3);
    for (int i = 0; i < 599; ++i) D3DDevice_Swap(0);
    CHECK(count_log_lines_starting_with("d3d: draws") == 0);
    D3DDevice_Swap(0);                                    // the 600th
    CHECK(count_log_lines_starting_with("d3d: draws 1 executed, 1 skipped (vsh: 1)") == 1);
    CHECK(detail::device().stats.executed == 0);
    CHECK(detail::device().stats.skipped[size_t(detail::SkipReason::Vsh)] == 0);
}

TEST_CASE("a converted primitive whose generated pattern is empty draws nothing and counts nothing") {
    D3dFixture f;
    create_jsrf_device();
    ColorUvVertex quads[8] = {};
    bind_stream(quads);
    D3DDevice_SetVertexShader(0x142);
    // A partial quad (3 vertices) has no whole quad: the NV2A draws nothing, so no triangle from v0..v2 (review of
    // Task 7). Not a skip either: like any draw with nothing to draw, it counts as neither executed nor skipped.
    D3DDevice_DrawVertices(8, 0, 3);
    // The same through indices: {0, 0, 1} is 3 indices, which make no quad.
    const uint16_t partial[3] = {0, 0, 1};
    D3DDevice_DrawIndexedVertices(8, 3, g_as<uint16_t>(partial));
    // A fan needs 3 vertices.
    D3DDevice_DrawVertices(7, 0, 2);
    // Begin/End with 3 vertices of a quad list.
    D3DDevice_SetVertexShader(0x1C4);
    D3DDevice_Begin(8);
    for (int i = 0; i < 3; ++i) D3DDevice_SetVertexData4f(-1, float(i), 0.0f, 0.5f, 1.0f);
    D3DDevice_End();
    CHECK(detail::frame().draws().empty());
    const detail::DrawStats& s = detail::device().stats;
    CHECK(s.executed == 0);
    for (size_t i = 0; i < size_t(detail::SkipReason::kCount); ++i) CHECK(s.skipped[i] == 0);
    // A whole quad plus a partial one still draws the whole quad only.
    D3DDevice_SetVertexShader(0x142);
    D3DDevice_DrawVertices(8, 0, 7);
    CHECK(only_draw().count == 6);
    // The frame stays valid rhi.
    D3DDevice_Swap(0);
    rhi::FrameList presented;
    REQUIRE(f.frames.pop_wait(presented, 0));
    CHECK(rhi::validate(presented).empty());
}

// The draw-state cache (draw_snapshot.h) must never hand a draw the previous draw's state when anything it is computed
// from changed: here every change is a direct write to the shadow slots, as the game makes them, with no setter call.
TEST_CASE("each draw follows the render and stage states the game writes directly between draws") {
    D3dFixture f;
    create_jsrf_device();
    bind_stream(kLogoQuad);
    D3DDevice_SetVertexShader(0x1C4);
    logo_stage(f);
    D3DTexture* tex = nullptr;
    REQUIRE(D3DDevice_CreateTexture(64, 64, 1, 0, 0x0C, 0, out(tex)) == kS_OK);
    D3DDevice_SetTexture(0, gp(tex));
    D3DDevice_DrawVertices(6, 0, 4);   // 0: SRCBLEND ONE, MAGFILTER POINT, MODULATE(TEXTURE, DIFFUSE)
    D3DDevice_DrawVertices(6, 0, 4);   // 1: nothing changed
    f.set_render_state(62, 0x302);     // SRCBLEND SRCALPHA
    D3DDevice_DrawVertices(6, 0, 4);   // 2
    f.set_stage_state(0, 3, 2);        // MAGFILTER LINEAR
    D3DDevice_DrawVertices(6, 0, 4);   // 3
    f.set_stage_state(0, 12, 2);       // COLOROP SELECTARG1 (ARG1 is TEXTURE)
    D3DDevice_DrawVertices(6, 0, 4);   // 4
    f.set_render_state(61, 0x80);      // ALPHAREF 0x80
    D3DDevice_DrawVertices(6, 0, 4);   // 5
    f.set_render_state(62, 1);         // SRCBLEND ONE again
    D3DDevice_DrawVertices(6, 0, 4);   // 6
    const auto& draws = detail::frame().draws();
    REQUIRE(draws.size() == 7);
    CHECK(draws[0].pipeline.src == rhi::BlendFactor::One);
    CHECK(draws[0].textures[0].sampler.mag == rhi::Filter::Point);
    CHECK(draws[0].program.stages[0].color_op == rhi::StageOp::Modulate);
    CHECK(draws[1].pipeline == draws[0].pipeline);
    CHECK(draws[1].program == draws[0].program);
    CHECK(draws[1].textures[0].sampler == draws[0].textures[0].sampler);
    CHECK(draws[2].pipeline.src == rhi::BlendFactor::SrcAlpha);
    CHECK(draws[2].textures[0].sampler.mag == rhi::Filter::Point);
    CHECK(draws[3].pipeline.src == rhi::BlendFactor::SrcAlpha);
    CHECK(draws[3].textures[0].sampler.mag == rhi::Filter::Linear);
    CHECK(draws[3].program.stages[0].color_op == rhi::StageOp::Modulate);
    CHECK(draws[4].program.stages[0].color_op == rhi::StageOp::SelectArg1);
    CHECK(draws[4].program.stages[0].color_arg1 == rhi::StageArg::Texture);
    CHECK(draws[4].pixel_uniforms.alpha_ref == 0.0f);
    CHECK(draws[5].pixel_uniforms.alpha_ref == doctest::Approx(0x80 / 255.0f));
    CHECK(draws[6].pipeline.src == rhi::BlendFactor::One);
    CHECK(draws[6].program == draws[5].program);
    D3DDevice_SetTexture(0, nullptr);
    D3DResource_Release(resource(tex));
}

// SetTexture writes only the dirty word, which is outside the guarded bytes, and the pixel shader is host state: the
// pixel key reads both, so the cache must miss on them.
TEST_CASE("each draw's pixel key follows the bound textures and the pixel shader, which no guarded byte shows") {
    D3dFixture f;
    create_jsrf_device();
    bind_stream(kLogoQuad);
    D3DDevice_SetVertexShader(0x1C4);
    logo_stage(f);
    D3DTexture* tex = nullptr;
    REQUIRE(D3DDevice_CreateTexture(64, 64, 1, 0, 0x0C, 0, out(tex)) == kS_OK);
    D3DDevice_SetTexture(0, gp(tex));
    D3DDevice_DrawVertices(6, 0, 4);   // 0: MODULATE(TEXTURE, DIFFUSE)
    D3DDevice_SetTexture(0, nullptr);
    D3DDevice_DrawVertices(6, 0, 4);   // 1: TEXTURE without a texture passes the diffuse colour through
    D3DDevice_SetTexture(0, gp(tex));
    D3DDevice_DrawVertices(6, 0, 4);   // 2: as 0
    detail::Device& d = detail::device();
    d.state.pixel_shader = 1;          // any non-zero handle selects the combiners; the key reads nothing else of it
    D3DDevice_DrawVertices(6, 0, 4);   // 3
    d.state.pixel_shader = 0;
    D3DDevice_DrawVertices(6, 0, 4);   // 4: as 0
    const auto& draws = detail::frame().draws();
    REQUIRE(draws.size() == 5);
    CHECK(draws[0].program.stages[0].color_op == rhi::StageOp::Modulate);
    CHECK(draws[0].textures[0].texture != 0);
    CHECK(draws[1].program.stages[0].color_op == rhi::StageOp::SelectArg1);
    CHECK(draws[1].program.stages[0].color_arg1 == rhi::StageArg::Diffuse);
    CHECK(draws[1].textures[0].texture == 0);
    CHECK(draws[2].program == draws[0].program);
    CHECK_FALSE(draws[2].program.combiners);
    CHECK(draws[3].program.combiners);
    CHECK_FALSE(draws[4].program.combiners);
    CHECK(draws[4].program == draws[0].program);
    D3DDevice_SetTexture(0, nullptr);
    D3DResource_Release(resource(tex));
}
