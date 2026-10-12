#pragma once
#include <cstdint>
#include <vector>

namespace xd3d8::detail {
// Reused by the draw-recording thread; only owned copies reach the renderer.
// M16 indexed-vertex ruling: preserve first-use order and every index occurrence.
class IndexedVertices {
public:
    bool compact(const uint8_t* source, uint32_t stride, uint32_t vertex_count,
                 const uint16_t* indices, uint32_t index_count, uint16_t base);
    const std::vector<uint8_t>& vertices() const { return vertices_; }
    const std::vector<uint16_t>& indices() const { return indices_; }
    uint32_t count() const { return uint32_t(source_indices_.size()); }
private:
    std::vector<uint32_t> remap_;
    std::vector<uint16_t> source_indices_, indices_;
    std::vector<uint8_t> vertices_;
};
}
