#pragma once
// Bounded vertex arithmetic (xshader/gpu_vertex.h VertexArithmetic): proving that every float lane a draw's vertex
// program reads is within xshader::vertex_value_bounded. The proof runs once per draw (VertexDrawData::resolve_lowering,
// on the render thread), so it is one inline pass over the bytes: no call per attribute, no copy, no branch per value.
#include <cstddef>
#include <cstdint>
#include "rhi/draw_types.h"

namespace rhi {
namespace detail {
// Four consecutive words of a vertex starting at byte_offset, with the lane masks applied to them: 0x7FFFFFFF on a
// float lane (clears the sign), 0 on any other word (never reads as large).
struct LaneGroup { uint32_t mask[4]; uint16_t byte_offset; };
} // namespace detail

// The prepared scan of one vertex layout. Bounded means the same as xshader::vertex_values_bounded on every float lane
// (Float1..Float4) of every attribute of every vertex read; UByte4Norm lanes are bytes / 255 and are not read.
//
// vertex_value_bounded(x) is `(bits(x) & 0x7FFFFFFF) <= 0x4B800000` (2^24 as float32 bits; NaN and infinity exceed it
// once the sign is cleared). So "every lane bounded" is "the largest sign-cleared lane word is at most the limit": the
// scan keeps a running maximum over the float lane words and compares once at the end. This is the same decision for
// every one of the 2^32 float bit patterns (tests/rhi/test_vertex_bounds.cpp: a dense sweep in every run, all 2^32 on
// demand with --no-skip).
//
// Two paths, one verdict:
//   word path    stride and every float offset are multiples of 4, the float lanes lie inside the stride and the stride
//                is at most 128 bytes: a 32-bit lane mask per word (0x7FFFFFFF on a float lane, 0 elsewhere) is applied
//                four words at a time (NEON on ARM, plain 32-bit code elsewhere). Only bytes inside one vertex are read.
//   run path     anything else (unaligned offsets, a lane read past the stride, huge strides): each float lane is loaded
//                at its byte offset, exactly where the per-attribute scan loaded it.
class VertexBoundsScan {
public:
    explicit VertexBoundsScan(const VertexLayout& layout);
    // Vertices [0, count) of `vertices`, layout.stride bytes apart.
    bool bounded(const uint8_t* vertices, size_t count) const;
    // The vertices vertices[order[i]], i in [0, count): a compacted indexed draw (xd3d8 IndexedVertices).
    bool bounded(const uint8_t* vertices, const uint16_t* order, size_t count) const;
    // Copies bytes [0, bytes) of `source` to `destination` and returns bounded(source, count), loading the bytes the
    // two share once (the gxm renderer copies a deferred NV2A draw's vertex run into its frame slot and proves it in
    // the same pass; spikes note, "Render-thread cost per draw"). The verdict is exactly bounded(source, count) whatever
    // `bytes` is: vertices past the copied bytes are scanned where they are, and copied bytes past the last vertex are
    // not scanned. On the word path the run is one sequence of words whose lane masks repeat every stride, so the
    // copy's loads are masked as they pass; the run path copies, then scans. The ranges must not overlap.
    bool copy_bounded(uint8_t* destination, const uint8_t* source, size_t bytes, size_t count) const;
    bool word_masked() const { return word_masked_; } // for tests: which path this layout takes
private:
    static constexpr size_t kMaxAttributes = 8;
    static constexpr size_t kMaxWords = 32;           // the word path's stride limit, 128 bytes
    struct Run { uint16_t byte_offset; uint8_t lanes; };
    template <typename Visit> bool scan(size_t count, Visit vertex_at) const;

    uint16_t stride_ = 0;
    bool word_masked_ = false;
    uint8_t group_count_ = 0, tail_count_ = 0, run_count_ = 0;
    uint32_t float_words_ = 0;        // word path: bit w set when word w of a vertex is a float lane
    detail::LaneGroup groups_[kMaxWords / 4];
    uint16_t tail_offsets_[3] = {};   // float words after the last whole group of four (word path)
    Run runs_[kMaxAttributes];        // run path: the float attributes in layout order
};

// Copies bytes [0, bytes) of `source` to `destination` (no overlap, no alignment needed) in 64-byte steps of 16-byte
// loads and stores, NEON on ARM, memcpy elsewhere. The gxm renderer's frame slots are uncached memory on the Vita
// (spec M17-D5), where sequential wide stores are the cheap way to write; copy_bounded uses the same steps.
void copy_run(uint8_t* destination, const uint8_t* source, size_t bytes);

} // namespace rhi
