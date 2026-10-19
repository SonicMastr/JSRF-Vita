#pragma once
#include <cstdint>
#include <vector>

namespace xd3d8::detail {
// Reused by the draw-recording thread; only owned copies reach the renderer.
// M16 indexed-vertex ruling: preserve first-use order and every index occurrence.
//
// compact() decides the order and rebases the indices without copying any vertex: gather() then copies the used
// vertices once, straight into the frame arena (M16 plan, survey item 8: there used to be a second copy, through a
// vector of compacted vertices that the arena then copied again).
class IndexedVertices {
public:
    // True when `index_count` indices (each at least `base`) use fewer than `vertex_count` of the `stride`-byte vertices
    // at `source`. `source` must stay valid until the last gather().
    bool compact(const uint8_t* source, uint32_t stride, uint32_t vertex_count,
                 const uint16_t* indices, uint32_t index_count, uint16_t base);
    // The used vertices, count() * stride bytes, into `out`: vertex i is source vertex order()[i].
    void gather(uint8_t* out) const;
    const std::vector<uint16_t>& order() const { return source_indices_; }   // source vertex (less base) per vertex
    const std::vector<uint16_t>& indices() const { return indices_; }        // the indices, renumbered to that order
    uint32_t count() const { return uint32_t(source_indices_.size()); }
    uint32_t stride() const { return stride_; }
    // Reserves room for draws of up to `vertices` vertices and `indices` indices, so compacting them never allocates.
    void reserve(uint32_t vertices, uint32_t indices) {
        remap_.reserve(vertices);
        source_indices_.reserve(vertices);
        indices_.reserve(indices);
    }
    // The bytes its scratch holds (the vectors' capacity).
    size_t bytes() const {
        return remap_.capacity() * sizeof(uint32_t) + (source_indices_.capacity() + indices_.capacity()) * sizeof(uint16_t);
    }
private:
    bool try_compact(uint32_t vertex_count, const uint16_t* indices, uint32_t index_count, uint16_t base);
    const uint8_t* source_ = nullptr;
    uint32_t stride_ = 0;
    std::vector<uint32_t> remap_;
    std::vector<uint16_t> source_indices_, indices_;
};
}
