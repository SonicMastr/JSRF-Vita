// M17 Task 8: the native GXM backend's geometry plan: index sources, line-strip expansion and splits of draws that
// need more than 65,536 vertices (spec M17-D5). Portable code: no libgxm.
#include <doctest/doctest.h>
#include <rhi/rhi.h>

#include <cstdint>
#include <cstring>
#include <vector>

#include "gxm/diagnostic_support.h"
#include "gxm/m17/geometry_plan.h"

namespace {
using namespace rhi;
namespace m17 = rhi::gxm::m17;

constexpr uint16_t kStride = 32;

// A draw over `vertex_count` vertices of kStride bytes, in `frame`'s arena, with no indices.
DrawCall make_draw(FrameList& frame, Prim prim, uint32_t first, uint32_t count, uint32_t vertex_count) {
    DrawCall draw;
    draw.prim = prim;
    draw.first = first;
    draw.count = count;
    draw.layout.stride = kStride;
    draw.layout.count = 1;
    draw.vertices = frame.allocate(size_t(vertex_count) * kStride);
    return draw;
}

// The same draw with the 16-bit `indices` appended to the arena; `first`/`count` then count indices.
DrawCall make_indexed_draw(FrameList& frame, Prim prim, uint32_t first, uint32_t count,
                           const std::vector<uint16_t>& indices, uint32_t vertex_count) {
    DrawCall draw = make_draw(frame, prim, first, count, vertex_count);
    draw.indices = frame.append(indices.data(), indices.size() * 2);
    return draw;
}

std::vector<uint16_t> generated(const FrameList& frame, const DrawCall& draw, const m17::GeometryPlan& plan) {
    std::vector<uint16_t> out(plan.index_count, 0xEEEE);
    // An odd destination: the slot copy must not assume alignment either.
    std::vector<uint8_t> bytes(plan.generated_index_bytes + 1, 0xCD);
    m17::write_generated_indices(frame, draw, plan, bytes.data() + 1);
    REQUIRE(plan.generated_index_bytes == size_t(plan.index_count) * 2);
    for (uint32_t i = 0; i < plan.index_count; ++i) std::memcpy(&out[i], bytes.data() + 1 + size_t(i) * 2, 2);
    CHECK(bytes[0] == 0xCD);   // nothing written before the destination
    return out;
}
}  // namespace

TEST_CASE("non-indexed lists draw from a static sequential index buffer at first * stride") {
    FrameList frame;
    const DrawCall draw = make_draw(frame, Prim::TriangleList, 6, 9, 20);
    const m17::GeometryPlan plan = m17::plan_geometry(draw);
    CHECK(plan.prim == m17::GxmPrimitive::Triangles);
    CHECK(plan.source == m17::IndexSource::StaticSequential);
    CHECK(plan.index_count == 9);
    CHECK(plan.generated_index_bytes == 0);
    CHECK(plan.arena_index_bytes == 0);
    CHECK(plan.stream_offset == 6u * kStride);
    REQUIRE(plan.splits.size() == 1);
    CHECK_FALSE(plan.was_split());
    CHECK(plan.splits[0].first_vertex == 0);
    CHECK(plan.splits[0].vertex_count == 9);
    CHECK(plan.splits[0].first_index == 0);
    CHECK(plan.splits[0].index_count == 9);
    CHECK(plan.splits[0].stream_offset == 6u * kStride);
}

TEST_CASE("each primitive maps to its GXM primitive and index source") {
    struct Row { Prim prim; uint32_t count; m17::GxmPrimitive gxm; m17::IndexSource source; uint32_t indices; };
    const Row rows[] = {
        {Prim::TriangleList, 6, m17::GxmPrimitive::Triangles, m17::IndexSource::StaticSequential, 6},
        {Prim::TriangleStrip, 5, m17::GxmPrimitive::TriangleStrip, m17::IndexSource::StaticSequential, 5},
        {Prim::LineList, 4, m17::GxmPrimitive::Lines, m17::IndexSource::StaticSequential, 4},
        {Prim::LineStrip, 4, m17::GxmPrimitive::Lines, m17::IndexSource::Generated, 6},
        {Prim::PointList, 3, m17::GxmPrimitive::Points, m17::IndexSource::StaticSequential, 3},
    };
    for (const Row& row : rows) {
        FrameList frame;
        const DrawCall draw = make_draw(frame, row.prim, 0, row.count, row.count);
        const m17::GeometryPlan plan = m17::plan_geometry(draw);
        CHECK(plan.prim == row.gxm);
        CHECK(plan.source == row.source);
        CHECK(plan.index_count == row.indices);
    }
}

TEST_CASE("indexed draws copy their index run and read vertices from the stream start") {
    FrameList frame;
    const std::vector<uint16_t> indices = {9, 9, 3, 4, 5, 6, 7, 8};
    const DrawCall draw = make_indexed_draw(frame, Prim::TriangleList, 2, 6, indices, 10);
    const m17::GeometryPlan plan = m17::plan_geometry(draw);
    CHECK(plan.prim == m17::GxmPrimitive::Triangles);
    CHECK(plan.source == m17::IndexSource::ArenaIndices);
    CHECK(plan.index_count == 6);
    CHECK(plan.arena_index_bytes == 12);
    CHECK(plan.generated_index_bytes == 0);
    CHECK(plan.stream_offset == 0);             // an index is relative to the first vertex of the run
    REQUIRE(plan.splits.size() == 1);
    CHECK(plan.splits[0].first_index == 0);     // the copy starts at index `first`
    CHECK(plan.splits[0].index_count == 6);
    CHECK(plan.splits[0].stream_offset == 0);
}

TEST_CASE("an indexed line strip becomes 2*(count-1) indices in source order from index first") {
    FrameList frame;
    const std::vector<uint16_t> indices = {50, 51, 52, 1, 2, 3, 4, 60};
    const DrawCall draw = make_indexed_draw(frame, Prim::LineStrip, 3, 4, indices, 64);
    const m17::GeometryPlan plan = m17::plan_geometry(draw);
    CHECK(plan.prim == m17::GxmPrimitive::Lines);
    CHECK(plan.source == m17::IndexSource::Generated);
    CHECK(plan.index_count == 6);
    CHECK(plan.generated_index_bytes == 12);
    CHECK(plan.stream_offset == 0);
    CHECK(generated(frame, draw, plan) == std::vector<uint16_t>{1, 2, 2, 3, 3, 4});
}

TEST_CASE("a non-indexed line strip with first > 0 is 0,1,1,2,... from a stream offset of first * stride") {
    FrameList frame;
    const DrawCall draw = make_draw(frame, Prim::LineStrip, 5, 4, 12);
    const m17::GeometryPlan plan = m17::plan_geometry(draw);
    CHECK(plan.source == m17::IndexSource::Generated);
    CHECK(plan.index_count == 6);
    CHECK(plan.generated_index_bytes == 12);
    CHECK(plan.stream_offset == 5u * kStride);
    CHECK(generated(frame, draw, plan) == std::vector<uint16_t>{0, 1, 1, 2, 2, 3});
}

TEST_CASE("a converted loop keeps its closing segment, repeated vertices and degenerate segments") {
    FrameList frame;
    // A loop is a strip whose last index repeats its first (vertex_path.cpp:233-236); a repeated vertex stays.
    const std::vector<uint16_t> loop = {0, 1, 2, 0};
    const DrawCall closed = make_indexed_draw(frame, Prim::LineStrip, 0, 4, loop, 3);
    CHECK(generated(frame, closed, m17::plan_geometry(closed)) == std::vector<uint16_t>{0, 1, 1, 2, 2, 0});
    const std::vector<uint16_t> degenerate = {4, 4, 7, 7};
    const DrawCall repeated = make_indexed_draw(frame, Prim::LineStrip, 0, 4, degenerate, 8);
    CHECK(generated(frame, repeated, m17::plan_geometry(repeated)) == std::vector<uint16_t>{4, 4, 4, 7, 7, 7});
}

TEST_CASE("indexed strips read arena indices that are not 4-byte aligned") {
    FrameList frame;
    DrawCall draw = make_draw(frame, Prim::LineStrip, 1, 4, 8);
    // Place the index run at an odd arena offset: the reads must not assume alignment (Cortex-A9).
    const ArenaRange run = frame.allocate(12);
    const uint16_t values[5] = {100, 5, 6, 7, 2};
    std::memcpy(frame.arena_bytes(run) + 1, values, sizeof values);
    draw.indices = ArenaRange{run.offset + 1, 10};
    const m17::GeometryPlan plan = m17::plan_geometry(draw);
    CHECK(generated(frame, draw, plan) == std::vector<uint16_t>{5, 6, 6, 7, 7, 2});
}

TEST_CASE("generated line indices match the diagnostic backend's expansion for indexed strips") {
    FrameList frame;
    const std::vector<uint16_t> indices = {3, 1, 4, 1, 5, 9, 2, 6};
    const DrawCall draw = make_indexed_draw(frame, Prim::LineStrip, 1, 6, indices, 10);
    const m17::GeometryPlan plan = m17::plan_geometry(draw);
    std::vector<uint16_t> expected(size_t(rhi::gxm::diagnostic_index_count(draw)));
    rhi::gxm::diagnostic_write_indices(frame, draw, expected.data());
    CHECK(plan.index_count == expected.size());
    CHECK(generated(frame, draw, plan) == expected);
}

TEST_CASE("a draw with too few vertices for its primitive plans nothing") {
    FrameList frame;
    const DrawCall draw = make_draw(frame, Prim::LineStrip, 0, 1, 4);
    const m17::GeometryPlan plan = m17::plan_geometry(draw);
    CHECK(plan.index_count == 0);
    CHECK(plan.splits.empty());
    CHECK(plan.generated_index_bytes == 0);
}

TEST_CASE("a non-indexed strip of 70,000 vertices splits at an even vertex, overlapping by 2") {
    FrameList frame;
    const DrawCall draw = make_draw(frame, Prim::TriangleStrip, 4, 70000, 70004);
    const m17::GeometryPlan plan = m17::plan_geometry(draw);
    CHECK(plan.source == m17::IndexSource::StaticSequential);
    REQUIRE(plan.splits.size() == 2);
    CHECK(plan.was_split());
    // 65,536 vertices fit one piece. The next starts two vertices before its end, at an even vertex (65,534), so the
    // strip's alternating winding continues unchanged, and its first triangle is the one that straddles the cut.
    CHECK(plan.splits[0].first_vertex == 0);
    CHECK(plan.splits[0].vertex_count == 65536);
    CHECK(plan.splits[0].stream_offset == 4u * kStride);
    CHECK(plan.splits[1].first_vertex == 65534);
    CHECK(plan.splits[1].vertex_count == 70000 - 65534);
    CHECK(plan.splits[1].stream_offset == size_t(4 + 65534) * kStride);
    CHECK(plan.splits[1].first_index == 0);          // every piece reads the sequential buffer from 0
    CHECK(plan.index_count == 65536 + (70000 - 65534));
    CHECK(plan.stream_offset == 4u * kStride);
}

TEST_CASE("every split strip piece starts even and the pieces cover the strip") {
    for (uint32_t count : {65537u, 65538u, 131069u, 131070u, 131071u, 131072u, 200000u, 300001u}) {
        FrameList frame;
        DrawCall draw;
        draw.prim = Prim::TriangleStrip;
        draw.count = count;
        draw.layout.stride = kStride;
        const m17::GeometryPlan plan = m17::plan_geometry(draw);
        REQUIRE_FALSE(plan.splits.empty());
        uint32_t covered_to = 0;
        for (size_t i = 0; i < plan.splits.size(); ++i) {
            const m17::Split& piece = plan.splits[i];
            CHECK(piece.vertex_count <= 65536);
            CHECK(piece.vertex_count >= 3);
            CHECK(piece.first_vertex % 2 == 0);
            if (i) CHECK(piece.first_vertex == covered_to - 2);   // overlap by 2
            covered_to = piece.first_vertex + piece.vertex_count;
        }
        CHECK(covered_to == count);
    }
}

TEST_CASE("a strip of exactly 65,536 vertices is not split") {
    FrameList frame;
    const DrawCall draw = make_draw(frame, Prim::TriangleStrip, 0, 65536, 65536);
    const m17::GeometryPlan plan = m17::plan_geometry(draw);
    CHECK(plan.splits.size() == 1);
    CHECK_FALSE(plan.was_split());
}

TEST_CASE("lists split at a primitive boundary and do not overlap") {
    struct Row { Prim prim; uint32_t count; uint32_t first_piece; uint32_t second_piece; };
    const Row rows[] = {
        {Prim::TriangleList, 70002, 65535, 4467},    // a multiple of 3
        {Prim::LineList, 70000, 65536, 4464},        // a multiple of 2
        {Prim::PointList, 70000, 65536, 4464},
    };
    for (const Row& row : rows) {
        FrameList frame;
        DrawCall draw;
        draw.prim = row.prim;
        draw.count = row.count;
        draw.layout.stride = kStride;
        draw.first = 3;
        const m17::GeometryPlan plan = m17::plan_geometry(draw);
        REQUIRE(plan.splits.size() == 2);
        CHECK(plan.splits[0].first_vertex == 0);
        CHECK(plan.splits[0].vertex_count == row.first_piece);
        CHECK(plan.splits[1].first_vertex == row.first_piece);
        CHECK(plan.splits[1].vertex_count == row.second_piece);
        CHECK(plan.splits[1].stream_offset == size_t(3 + row.first_piece) * kStride);
        CHECK(plan.index_count == row.count);
    }
}

TEST_CASE("a non-indexed draw far from the start needs no split: the stream base moves, not the indices") {
    // The old diagnostic backend refused first + count > 65,536; the stream offset removes that limit.
    FrameList frame;
    DrawCall draw;
    draw.prim = Prim::TriangleList;
    draw.first = 100000;
    draw.count = 30;
    draw.layout.stride = kStride;
    const m17::GeometryPlan plan = m17::plan_geometry(draw);
    CHECK(plan.splits.size() == 1);
    CHECK(plan.stream_offset == size_t(100000) * kStride);
}

TEST_CASE("a non-indexed line strip over 65,536 vertices splits with one vertex of overlap") {
    FrameList frame;
    const DrawCall draw = make_draw(frame, Prim::LineStrip, 0, 70000, 70000);
    const m17::GeometryPlan plan = m17::plan_geometry(draw);
    REQUIRE(plan.splits.size() == 2);
    CHECK(plan.splits[0].first_vertex == 0);
    CHECK(plan.splits[0].vertex_count == 65536);
    CHECK(plan.splits[0].first_index == 0);
    CHECK(plan.splits[0].index_count == 2u * 65535);
    // The next piece starts at the last vertex of the first: segment (65535, 65536) is its first.
    CHECK(plan.splits[1].first_vertex == 65535);
    CHECK(plan.splits[1].vertex_count == 70000 - 65535);
    CHECK(plan.splits[1].first_index == 2u * 65535);
    CHECK(plan.splits[1].index_count == 2u * (70000 - 65535 - 1));
    CHECK(plan.splits[1].stream_offset == size_t(65535) * kStride);
    CHECK(plan.index_count == plan.splits[0].index_count + plan.splits[1].index_count);
    CHECK(plan.generated_index_bytes == size_t(plan.index_count) * 2);
    const std::vector<uint16_t> indices = generated(frame, draw, plan);
    // Piece-relative: each piece's indices start again from its own first vertex.
    CHECK(indices[0] == 0);
    CHECK(indices[1] == 1);
    CHECK(indices[2u * 65535 - 2] == 65534);
    CHECK(indices[2u * 65535 - 1] == 65535);
    CHECK(indices[2u * 65535] == 0);
    CHECK(indices[2u * 65535 + 1] == 1);
    CHECK(indices.back() == 70000 - 65535 - 1);
}

TEST_CASE("write_generated_indices writes nothing for a source that needs no generation") {
    FrameList frame;
    const DrawCall draw = make_draw(frame, Prim::TriangleList, 0, 3, 3);
    const m17::GeometryPlan plan = m17::plan_geometry(draw);
    uint8_t bytes[8];
    std::memset(bytes, 0xAB, sizeof bytes);
    m17::write_generated_indices(frame, draw, plan, bytes);
    for (uint8_t b : bytes) CHECK(b == 0xAB);
}
