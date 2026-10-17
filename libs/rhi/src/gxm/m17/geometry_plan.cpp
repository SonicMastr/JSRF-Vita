#include "gxm/m17/geometry_plan.h"

#include <algorithm>
#include <cstring>

namespace rhi::gxm::m17 {

namespace {

// The most vertices one non-indexed piece can draw: the sequential buffer's indices are all below kMaxIndexedVertices.
constexpr uint32_t kMaxPieceVertices = kMaxIndexedVertices;

// The fewest vertices a draw of `prim` needs to draw anything (the same minimums as rhi::validate).
uint32_t minimum_vertices(Prim prim) {
    switch (prim) {
        case Prim::TriangleList:
        case Prim::TriangleStrip: return 3;
        case Prim::LineList:
        case Prim::LineStrip: return 2;
        case Prim::PointList: return 1;
    }
    return 1;
}

// How a non-indexed draw is cut: the most vertices of a piece, and how far the next piece starts after this one's
// start. advance < max_vertices means the pieces overlap (see the header for why each primitive needs what it does).
struct PieceRule {
    uint32_t max_vertices;
    uint32_t advance;
};

PieceRule piece_rule(Prim prim) {
    switch (prim) {
        case Prim::TriangleList: return {kMaxPieceVertices - 1, kMaxPieceVertices - 1};   // 63,999, a multiple of 3
        case Prim::TriangleStrip: return {kMaxPieceVertices, kMaxPieceVertices - 2};   // 63,998 is even
        case Prim::LineList: return {kMaxPieceVertices, kMaxPieceVertices};
        case Prim::LineStrip: return {kMaxPieceVertices, kMaxPieceVertices - 1};
        case Prim::PointList: return {kMaxPieceVertices, kMaxPieceVertices};
    }
    return {kMaxPieceVertices, kMaxPieceVertices};
}

// A 16-bit value read from the arena without assuming alignment (arena offsets may be odd; Cortex-A9).
uint16_t read_u16(const uint8_t* bytes) {
    uint16_t value;
    std::memcpy(&value, bytes, 2);
    return value;
}

void write_u16(uint8_t* bytes, uint16_t value) {
    std::memcpy(bytes, &value, 2);
}

}  // namespace

GeometryPlan plan_geometry(const DrawCall& draw) {
    GeometryPlan plan;
    plan.prim = to_gxm_primitive(draw.prim);
    const bool indexed = draw.indices.size != 0;
    const bool line_strip = draw.prim == Prim::LineStrip;
    plan.source = line_strip ? IndexSource::Generated
                             : (indexed ? IndexSource::ArenaIndices : IndexSource::StaticSequential);
    if (draw.count < minimum_vertices(draw.prim)) return plan;   // nothing to draw: no pieces, no indices

    if (indexed) {
        // One piece: the indices are 16-bit, so the vertices they name always fit. Index values are relative to the
        // start of the vertex run, hence no stream shift.
        Split piece;
        piece.index_count = line_strip ? (draw.count - 1) * 2 : draw.count;
        plan.splits.push_back(piece);
        plan.index_count = piece.index_count;
        if (line_strip) plan.generated_index_bytes = size_t(piece.index_count) * 2;
        else plan.arena_index_bytes = size_t(piece.index_count) * 2;
        return plan;
    }

    // Non-indexed: the stream base moves to `first * stride` and the indices run from 0, so `first` is not limited to
    // the 16-bit range; only a piece's own vertex count is.
    const PieceRule rule = piece_rule(draw.prim);
    uint32_t start = 0;
    uint32_t next_index = 0;
    for (;;) {
        Split piece;
        piece.first_vertex = start;
        piece.vertex_count = std::min(rule.max_vertices, draw.count - start);
        piece.stream_offset = (size_t(draw.first) + start) * draw.layout.stride;
        piece.first_index = line_strip ? next_index : 0;
        piece.index_count = line_strip ? (piece.vertex_count - 1) * 2 : piece.vertex_count;
        plan.splits.push_back(piece);
        next_index += piece.index_count;
        if (start + piece.vertex_count >= draw.count) break;
        start += rule.advance;
    }
    plan.index_count = next_index;
    plan.stream_offset = plan.splits.front().stream_offset;
    if (line_strip) plan.generated_index_bytes = size_t(plan.index_count) * 2;
    return plan;
}

bool indices_within_limit(const FrameList& frame, const DrawCall& draw, uint32_t* offending) {
    if (draw.indices.size == 0) return true;
    const size_t vertex_count = draw.layout.stride ? draw.vertices.size / draw.layout.stride : 0;
    if (vertex_count <= kMaxIndexedVertices) return true;   // every index is below the vertex count (rhi::validate)
    const uint8_t* source = frame.arena().data() + draw.indices.offset + size_t(draw.first) * 2;
    for (uint32_t i = 0; i < draw.count; ++i) {
        const uint16_t index = read_u16(source + size_t(i) * 2);
        if (index >= kMaxIndexedVertices) {
            if (offending) *offending = index;
            return false;
        }
    }
    return true;
}

void write_generated_indices(const FrameList& frame, const DrawCall& draw, const GeometryPlan& plan, uint8_t* dst) {
    if (plan.source != IndexSource::Generated) return;
    const uint8_t* arena = frame.arena().data();
    for (const Split& piece : plan.splits) {
        uint8_t* out = dst + size_t(piece.first_index) * 2;
        if (draw.indices.size != 0) {
            // Source order, absolute values: segment i joins index first+i and first+i+1.
            const uint8_t* source = arena + draw.indices.offset + size_t(draw.first) * 2;
            uint16_t previous = read_u16(source);
            for (uint32_t i = 1; i < draw.count; ++i) {
                const uint16_t current = read_u16(source + size_t(i) * 2);
                write_u16(out, previous);
                write_u16(out + 2, current);
                out += 4;
                previous = current;
            }
        } else {
            // Piece-relative: the piece's stream base is its first vertex, so segment j is (j, j+1).
            for (uint32_t j = 0; j + 1 < piece.vertex_count; ++j) {
                write_u16(out, uint16_t(j));
                write_u16(out + 2, uint16_t(j + 1));
                out += 4;
            }
        }
    }
}

}  // namespace rhi::gxm::m17
