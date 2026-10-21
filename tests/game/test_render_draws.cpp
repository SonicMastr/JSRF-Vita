// The primitive batch's methods (game/src/render/draw_calls.cpp, spec M20): what each draw adds to the statistics and
// the XDK call it makes, with its arguments and order. The XDK is a fake that records the calls.
#include <doctest/doctest.h>

#include <vector>

#include "render/render.h"
#include "render_fixture.h"

namespace rn = game::render;
using namespace render_test;

namespace {

constexpr xmem::GuestAddr kVertexBuffer = 0x00274800;
constexpr xmem::GuestAddr kIndexBuffer = 0x00274000;

struct DrawFixture : Fixture {
    DrawFixture() {
        at<uint32_t>(kObject + 0x04) = kVertexBuffer;
        at<uint32_t>(kObject + 0x08) = kIndexBuffer;
        at<uint32_t>(kObject + 0x0C) = 0x5EAD;
        at<uint32_t>(kObject + 0x10) = 32;
        at<uint32_t>(kObject + 0x14) = 10;   // vertex_count
        at<uint32_t>(kObject + 0x18) = 7;    // strip_index_count
        at<uint32_t>(kObject + 0x1C) = 5;    // list_triangle_count
        at<uint32_t>(kStatistics + 8) = 100;
        at<uint32_t>(kStatistics + 0xC) = 20;
        at<uint32_t>(0x0019DED4) = 0x00C00000;   // the index data D3D remembers
    }
    uint32_t primitives() { return at<uint32_t>(kStatistics + 8); }
    uint32_t draws() { return at<uint32_t>(kStatistics + 0xC); }
};

}  // namespace

TEST_CASE("batch: set_stream_source passes the stream, the buffer and the stride") {
    DrawFixture f;
    CHECK(rn::set_stream_source(kObject, 3) == 0);
    REQUIRE(f.calls.size() == 1);
    CHECK(f.calls[0].target == rn::xdk::kSetStreamSource);
    CHECK(f.calls[0].convention == g::Convention::Stdcall);
    CHECK(f.calls[0].args == std::vector<uint32_t>{3, kVertexBuffer, 32});
}

TEST_CASE("batch: set_vertex_shader sets a new shader once and remembers it") {
    DrawFixture f;
    f.at<uint32_t>(0x00264C1C) = 0x1111;
    CHECK(rn::set_vertex_shader(kObject) == 0);
    REQUIRE(f.calls.size() == 1);
    CHECK(f.calls[0].target == rn::xdk::kSetVertexShader);
    CHECK(f.calls[0].args == std::vector<uint32_t>{0x5EAD});
    CHECK(f.at<uint32_t>(0x00264C1C) == 0x5EADu);
    // The same shader again makes no call.
    CHECK(rn::set_vertex_shader(kObject) == 0);
    CHECK(f.calls.size() == 1);
}

TEST_CASE("batch: set_vertex_shader returns 1 and does nothing while 0x00264C18 blocks it") {
    DrawFixture f;
    f.at<uint32_t>(0x00264C18) = 7;
    f.at<uint32_t>(0x00264C1C) = 0x1111;
    CHECK(rn::set_vertex_shader(kObject) == 1);
    CHECK(f.calls.empty());
    CHECK(f.at<uint32_t>(0x00264C1C) == 0x1111u);
}

TEST_CASE("batch: the triangle strip of all vertices counts vertices - 2 and sends them all") {
    DrawFixture f;
    CHECK(rn::draw_triangle_strip_all(kObject) == 0);
    CHECK(f.primitives() == 108u);
    CHECK(f.draws() == 21u);
    REQUIRE(f.calls.size() == 1);
    CHECK(f.calls[0].target == rn::xdk::kDrawVertices);
    CHECK(f.calls[0].args == std::vector<uint32_t>{6, 0, 10});
}

TEST_CASE("batch: the triangle list of all vertices is vertices / 3 triangles, 3 vertices each") {
    DrawFixture f;
    rn::draw_triangle_list_all(kObject);
    CHECK(f.primitives() == 103u);
    CHECK(f.calls[0].args == std::vector<uint32_t>{5, 0, 9});
    // The division is exact for any count: 0xFFFFFFFF / 3 = 0x55555555 (the multiply by 0xAAAAAAAB, halved high word).
    f.at<uint32_t>(kObject + 0x14) = 0xFFFFFFFFu;
    f.at<uint32_t>(kStatistics + 8) = 0;
    rn::draw_triangle_list_all(kObject);
    CHECK(f.primitives() == 0x55555555u);
    CHECK(f.calls[1].args == std::vector<uint32_t>{5, 0, 0xFFFFFFFFu});
}

TEST_CASE("batch: the n-primitive draws send the vertices their primitive needs") {
    struct Case {
        uint32_t (*draw)(xmem::GuestAddr, uint32_t);
        uint32_t type, vertices;
    };
    const Case cases[] = {{rn::draw_triangle_strip_n, 6, 9},  {rn::draw_triangle_list_n, 5, 21},
                          {rn::draw_quad_list_n, 8, 28},       {rn::draw_line_strip_n, 4, 8},
                          {rn::draw_line_list_n, 2, 14},       {rn::draw_point_list_n, 1, 7}};
    for (const Case& c : cases) {
        DrawFixture f;
        INFO("primitive type " << c.type);
        CHECK(c.draw(kObject, 7) == 0);
        CHECK(f.primitives() == 107u);
        CHECK(f.draws() == 21u);
        REQUIRE(f.calls.size() == 1);
        CHECK(f.calls[0].target == rn::xdk::kDrawVertices);
        CHECK(f.calls[0].args == std::vector<uint32_t>{c.type, 0, c.vertices});
    }
}

TEST_CASE("batch: the all-vertices draws of quads, lines and points") {
    {
        DrawFixture f;   // 10 vertices: 2 quads counted, all 10 vertices sent
        rn::draw_quad_list_all(kObject);
        CHECK(f.primitives() == 102u);
        CHECK(f.calls[0].args == std::vector<uint32_t>{8, 0, 10});
    }
    {
        DrawFixture f;   // a strip of 10 vertices is 9 lines
        rn::draw_line_strip_all(kObject);
        CHECK(f.primitives() == 109u);
        CHECK(f.calls[0].args == std::vector<uint32_t>{4, 0, 10});
    }
    {
        DrawFixture f;   // 11 vertices of a list are 5 lines: the odd vertex is not sent
        f.at<uint32_t>(kObject + 0x14) = 11;
        rn::draw_line_list_all(kObject);
        CHECK(f.primitives() == 105u);
        CHECK(f.calls[0].args == std::vector<uint32_t>{2, 0, 10});
    }
    {
        DrawFixture f;
        rn::draw_point_list_all(kObject);
        CHECK(f.primitives() == 110u);
        CHECK(f.calls[0].args == std::vector<uint32_t>{1, 0, 10});
    }
}

TEST_CASE("batch: the indexed draws set the index buffer, then draw over the index data D3D remembers") {
    {
        DrawFixture f;   // 5 triangles from the start
        CHECK(rn::draw_indexed_list_all(kObject) == 0);
        CHECK(f.primitives() == 105u);
        CHECK(f.draws() == 21u);
        REQUIRE(f.calls.size() == 2);
        CHECK(f.calls[0].target == rn::xdk::kSetIndices);
        CHECK(f.calls[0].args == std::vector<uint32_t>{kIndexBuffer, 0});
        CHECK(f.calls[1].target == rn::xdk::kDrawIndexedVertices);
        CHECK(f.calls[1].args == std::vector<uint32_t>{5, 15, 0x00C00000});
    }
    {
        DrawFixture f;   // 7 indices of a strip: 5 triangles
        rn::draw_indexed_strip_all(kObject);
        CHECK(f.primitives() == 105u);
        CHECK(f.calls[1].args == std::vector<uint32_t>{6, 7, 0x00C00000});
    }
    {
        DrawFixture f;   // 4 triangles from index 10: 20 bytes in
        rn::draw_indexed_list_n(kObject, 4, 10);
        CHECK(f.primitives() == 104u);
        CHECK(f.calls[1].args == std::vector<uint32_t>{5, 12, 0x00C00014});
    }
    {
        DrawFixture f;   // 4 triangles of a strip are 6 indices
        rn::draw_indexed_strip_n(kObject, 4, 10);
        CHECK(f.primitives() == 104u);
        CHECK(f.calls[1].args == std::vector<uint32_t>{6, 6, 0x00C00014});
    }
}

TEST_CASE("batch: the index data address is read after SetIndices, which may change it") {
    DrawFixture f;
    f.on_call = [&f](const Made& m) {
        if (m.target == rn::xdk::kSetIndices) f.at<uint32_t>(0x0019DED4) = 0x00D00000;
    };
    rn::draw_indexed_list_n(kObject, 1, 2);
    CHECK(f.calls[1].args == std::vector<uint32_t>{5, 3, 0x00D00004});
}

TEST_CASE("batch: the draws count before the XDK call, so the statistics show a draw the XDK stopped") {
    DrawFixture f;
    uint32_t seen = 0;
    f.on_call = [&](const Made&) { seen = f.primitives(); };
    rn::draw_point_list_n(kObject, 3);
    CHECK(seen == 103u);
}

TEST_CASE("batch: lock_vertex_buffer and read_index_buffer_word") {
    DrawFixture f;
    CHECK(rn::lock_vertex_buffer(kObject, 0x1234, 0x5678) == 0);
    REQUIRE(f.calls.size() == 1);
    CHECK(f.calls[0].target == rn::xdk::kVertexBufferLock);
    CHECK(f.calls[0].args == std::vector<uint32_t>{kVertexBuffer, 0, 0, 0x1234, 0x5678});
    f.at<uint32_t>(kIndexBuffer + 4) = 0xCAFEF00D;
    CHECK(rn::read_index_buffer_word(kObject, kScratch, 0) == 0);
    CHECK(f.at<uint32_t>(kScratch) == 0xCAFEF00Du);
}
