#include "xd3d8_back/indexed_vertices.h"
#include <cstring>
#include <limits>

namespace xd3d8::detail {
bool IndexedVertices::compact(const uint8_t* source, uint32_t stride, uint32_t vertex_count,
                             const uint16_t* indices, uint32_t index_count, uint16_t base) {
    source_ = source; stride_ = stride;
    if (try_compact(vertex_count, indices, index_count, base)) return true;
    // Nothing of a refused compaction may survive: count() is 0 and gather() copies nothing.
    source_indices_.clear(); indices_.clear();
    return false;
}

bool IndexedVertices::try_compact(uint32_t vertex_count, const uint16_t* indices, uint32_t index_count,
                                  uint16_t base) {
    source_indices_.clear(); indices_.clear();
    // The recorder already bounds guest reads. Keep the remap bounded by the
    // RHI's U16 index domain, including index 65535 (M3b primitive contract).
    if (!source_ || !indices || !stride_ || !vertex_count || vertex_count > 65536 || !index_count)
        return false;
    // M16 native-hierarchy: avoid remapping when occurrences cover the span
    // by count. Duplicates can hide profitable compaction; retaining the raw
    // GPU inputs still preserves every fetched vertex and primitive order.
    if (index_count >= vertex_count) return false;
    remap_.assign(vertex_count, UINT32_MAX);
    indices_.resize(index_count);
    for (uint32_t i = 0; i < index_count; ++i) {
        if (indices[i] < base) return false;
        const uint32_t old = uint32_t(indices[i]) - base;
        if (old >= vertex_count) return false;
        auto& mapped = remap_[old];
        if (mapped == UINT32_MAX) {
            mapped = uint32_t(source_indices_.size());
            source_indices_.push_back(uint16_t(old));
        }
        indices_[i] = uint16_t(mapped);
    }
    // Dense draws retain their original vertex order and bulk-copy path.
    if (source_indices_.size() == vertex_count) return false;
    const uint64_t bytes = uint64_t(source_indices_.size()) * stride_;
    if (bytes > std::numeric_limits<size_t>::max()) return false;
    return true;
}

void IndexedVertices::gather(uint8_t* out) const {
    for (size_t i = 0; i < source_indices_.size(); ++i)
        std::memcpy(out + i * stride_, source_ + size_t(source_indices_[i]) * stride_, stride_);
}
}
