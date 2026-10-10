#pragma once
// The verified vitaGL compressed-upload path divides sub-four-pixel mip
// dimensions by four. Its resulting zero-axis RAW64/RAW128 transfer must
// still copy one block along that axis (M15 Vita driver notes).
#include <cstdint>
#include <cstring>
#include <algorithm>

namespace rhi::gles2 {
struct CompressedTailLayout {
    uint32_t rows = 0;
    uint32_t row_bytes = 0;
    uint32_t source_stride = 0;
    explicit operator bool() const { return rows != 0; }
};

inline CompressedTailLayout compressed_tail_layout(uint32_t width, uint32_t height, uint32_t block_bytes,
                                                 int32_t source_stride) {
    // The archive supports at most 4096 pixels, hence 1024 compressed blocks.
    if ((width && height) || width > 1024 || height > 1024 || source_stride < 0 || source_stride > 16384 ||
        (block_bytes != 8 && block_bytes != 16)) return {};
    const uint32_t rows = std::max(height, 1u);
    const uint32_t row_bytes = std::max(width, 1u) * block_bytes;
    return {rows, row_bytes, std::max(uint32_t(source_stride), row_bytes)};
}

inline void copy_compressed_tail(const CompressedTailLayout& layout, const void* source, void* destination) {
    // With one block along an axis, rectangular swizzling is linear along
    // the other. texture_swizzler.o's scalar address recurrence reduces to
    // consecutive blocks when its minimum dimension is one (Vita notes).
    const auto* from = static_cast<const uint8_t*>(source);
    auto* to = static_cast<uint8_t*>(destination);
    for (uint32_t row = 0; row < layout.rows; ++row)
        std::memcpy(to + row * layout.row_bytes, from + row * layout.source_stride, layout.row_bytes);
}
} // namespace rhi::gles2
