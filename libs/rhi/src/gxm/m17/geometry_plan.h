#pragma once
// M17 native GXM renderer: how one draw's primitives reach libgxm (spec M17-D5; plan Task 8).
//
// The GPU draws only indexed primitives (sceGxmDraw takes an index buffer), and GXM has no line strip. So every RHI
// draw becomes one or more indexed GXM draws, and this planner decides, with no libgxm call, where each draw's indices
// come from and how far its vertex stream is shifted:
//
//   Indexed draw          the draw's own 16-bit indices, copied from the frame arena (ArenaIndices). They are
//                         relative to the first byte of the draw's vertex run, so the stream shift is 0.
//   Non-indexed draw      one static sequential buffer 0, 1, 2, ... (StaticSequential), with the stream base moved to
//                         `first * stride`. Indices stay 16-bit and below 64,000, so one piece draws at most 64,000
//                         vertices (see kMaxIndexedVertices).
//   Line strip            GXM has only LINES: 2*(count-1) indices, (v0,v1), (v1,v2), ... in the source order, written
//                         into the frame slot (Generated). Repeated vertices, degenerate segments and the closing
//                         segment of a converted loop (a strip whose last index repeats its first,
//                         vertex_path.cpp:233-236) stay.
//
// A non-indexed draw of more than 64,000 vertices is split at a primitive boundary and the split is counted:
//   triangle list   pieces of 63,999 vertices (a multiple of 3), no overlap;
//   line list       pieces of 64,000 vertices (even), no overlap;
//   point list      pieces of 64,000 vertices, no overlap;
//   triangle strip  pieces of 64,000 vertices that restart at an EVEN vertex (63,998) and overlap by 2, so a piece's
//                   first triangle is the one that straddles the cut and the strip's alternating winding continues;
//   line strip      pieces of 64,000 vertices overlapping by 1: the next piece's first segment is the one that
//                   crosses the cut.
// Each piece has its own stream base, so its indices run from 0 again. Indexed draws are never split: their indices
// are 16-bit already, and indices_within_limit() refuses one that names a vertex of 64,000 or more.
//
// Why 64,000 and not 65,536: VitaSDK's psp2/gxm.h line 931 says of SCE_GXM_INDEX_SOURCE_INDEX_16BIT "Values must be
// lower than 64000" (Sony's headers state no limit; the lower bound is taken). No measured route splits a draw
// (notes/2026-10-17-m17-gxm-spikes.md, census), so the lower limit costs nothing.
#include <cstddef>
#include <cstdint>
#include <vector>

#include <rhi/rhi.h>

#include "gxm/m17/plan_types.h"

namespace rhi::gxm::m17 {

// The most vertices one GXM index buffer entry may name: 16-bit index values must be lower than this (psp2/gxm.h:931).
constexpr uint32_t kMaxIndexedVertices = 64000;

enum class IndexSource : uint8_t {
    ArenaIndices,       // copy `index_count` indices from the draw's index run, starting at element `first`
    StaticSequential,   // the shared buffer 0, 1, 2, ...; piece p draws its first `index_count` entries
    Generated,          // write_generated_indices() writes them into the frame slot
};

// One sceGxmDraw. For a draw that is not split there is exactly one.
struct Split {
    uint32_t first_vertex = 0;   // non-indexed: first source vertex of the piece, counted from the draw's `first`
    uint32_t vertex_count = 0;   // non-indexed: vertices the piece spans; 0 for an indexed draw
    uint32_t first_index = 0;    // where the piece's indices start in the index buffer it uses (the generated array
                                 // for Generated; 0 for the sequential buffer and for the copied index run)
    uint32_t index_count = 0;    // indices the piece draws
    size_t stream_offset = 0;    // bytes to add to the draw's vertex run base: (first + first_vertex) * stride
};

// The pieces of one draw. The renderer plans every draw on its render thread, and almost every draw is one piece (no
// measured route splits a draw, spikes note "Census"), so the first piece is held inline and only a split draw
// allocates (K1: a heap allocation and release per draw is a measurable cost on the Vita's newlib).
class SplitList {
public:
    void push_back(const Split& piece) {
        if (count_ == 0) first_ = piece;
        else more_.push_back(piece);
        ++count_;
    }
    size_t size() const { return count_; }
    bool empty() const { return count_ == 0; }
    const Split& operator[](size_t index) const { return index == 0 ? first_ : more_[index - 1]; }
    const Split& front() const { return first_; }

    class const_iterator {
    public:
        const_iterator(const SplitList* list, size_t index) : list_(list), index_(index) {}
        const Split& operator*() const { return (*list_)[index_]; }
        const Split* operator->() const { return &(*list_)[index_]; }
        const_iterator& operator++() {
            ++index_;
            return *this;
        }
        bool operator==(const const_iterator& other) const { return index_ == other.index_; }
        bool operator!=(const const_iterator& other) const { return index_ != other.index_; }

    private:
        const SplitList* list_;
        size_t index_;
    };
    const_iterator begin() const { return {this, 0}; }
    const_iterator end() const { return {this, count_}; }

private:
    Split first_;
    std::vector<Split> more_;   // pieces 1, 2, ... of a split draw
    size_t count_ = 0;
};

struct GeometryPlan {
    GxmPrimitive prim = GxmPrimitive::Triangles;
    IndexSource source = IndexSource::StaticSequential;
    uint32_t index_count = 0;             // all pieces together (overlaps counted twice)
    size_t generated_index_bytes = 0;     // bytes write_generated_indices() writes; 0 unless Generated
    size_t arena_index_bytes = 0;         // bytes to copy from the arena index run; 0 unless ArenaIndices
    size_t stream_offset = 0;             // the first piece's stream_offset
    SplitList splits;                     // empty when the draw has too few vertices for its primitive

    bool was_split() const { return splits.size() > 1; }
};

// Plans one draw. Allocation-free unless the draw is split; the draw must have passed rhi::validate.
GeometryPlan plan_geometry(const DrawCall& draw);

// True when every index of an indexed draw is below kMaxIndexedVertices, which libgxm requires of 16-bit index values.
// rhi::validate already keeps each index below the draw's vertex count, so a vertex run of at most 64,000 vertices needs no
// scan; a longer one is scanned over the draw's own indices (`first`, `count`). On failure `offending` (when not null)
// receives the first index that is too large. A non-indexed draw is always within the limit.
bool indices_within_limit(const FrameList& frame, const DrawCall& draw, uint32_t* offending);

// Writes the plan's generated indices (plan.generated_index_bytes bytes) to `dst`, which need not be aligned. Does
// nothing for a plan whose source is not Generated. Arena index reads use memcpy: arena offsets may be unaligned.
void write_generated_indices(const FrameList& frame, const DrawCall& draw, const GeometryPlan& plan, uint8_t* dst);

}  // namespace rhi::gxm::m17
