#include "texture_layout.h"
#include <algorithm>
#include <cstring>
#include <utility>
#include <vector>

namespace rhi::gxm::m17 {
namespace {
uint32_t padded_extent(uint32_t value) {
    uint32_t result = 1;
    while (result < value) result *= 2;
    return result;
}
}

uint32_t morton_index(uint32_t x, uint32_t y, uint32_t width, uint32_t height) {
    // SDK sce_texture_core common/swizzle.cpp: Morton order takes Y's bit first, then X's, and packs the remaining
    // bits of a rectangular extent.
    uint32_t result = 0, output_bit = 1;
    for (uint32_t bit = 1; bit < width || bit < height; bit *= 2) {
        if (bit < height) { if (y & bit) result |= output_bit; output_bit *= 2; }
        if (bit < width) { if (x & bit) result |= output_bit; output_bit *= 2; }
    }
    return result;
}

void morton_copy_rgba8(const uint8_t* src, uint32_t width, uint32_t height, uint8_t* dst) {
    for (uint32_t y = 0; y < height; ++y) for (uint32_t x = 0; x < width; ++x)
        std::memcpy(dst + size_t(morton_index(x, y, width, height)) * 4, src + (size_t(y) * width + x) * 4, 4);
}

void normalize_ubc2_block(const uint8_t* src, uint8_t* dst) {
    // M16-D8 / device BC v1: UBC2 ascending endpoints select the three-colour palette, unlike BC2's mandatory four
    // colours. Preserve DXT3 exactly by exchanging endpoints and XORing selector bit zero (0<->1, 2<->3). Equal
    // endpoints make all four BC2 colours identical, so select colour zero for every texel. Alpha is independent and
    // unchanged. Only encoded bytes cross to CDRAM.
    const uint16_t first = uint16_t(src[8]) | uint16_t(uint16_t(src[9]) << 8);
    const uint16_t second = uint16_t(src[10]) | uint16_t(uint16_t(src[11]) << 8);
    if (first > second) { if (dst != src) std::memcpy(dst, src, 16); return; }
    uint8_t color[8]; std::memcpy(color, src + 8, 8);
    if (first == second) std::memset(color + 4, 0, 4);
    else {
        std::swap(color[0], color[2]); std::swap(color[1], color[3]);
        for (unsigned i = 4; i < 8; ++i) color[i] ^= 0x55;   // selector bit zero of each of the 16 two-bit selectors
    }
    if (dst != src) std::memcpy(dst, src, 8);
    std::memcpy(dst + 8, color, 8);
}

void reorder_bc(TextureFormat format, const uint8_t* src, uint32_t width, uint32_t height, uint8_t* dst) {
    // A block format bottoms out at one block.
    reorder_bc(format, src, width, height, std::max(padded_extent(width), 4u), std::max(padded_extent(height), 4u), dst);
}

void reorder_bc(TextureFormat format, const uint8_t* src, uint32_t width, uint32_t height, uint32_t storage_width,
                uint32_t storage_height, uint8_t* dst) {
    // SDK gxt_util.cpp: UBC blocks are 4x4, keep their encoded bytes and swizzle the block grid, padded to
    // power-of-two extents. Column addresses are computed once per level, not once per block.
    const uint32_t block_bytes = format == TextureFormat::BC1 ? 8 : 16;
    const uint32_t columns = (width + 3) / 4, rows = (height + 3) / 4;
    const uint32_t grid_width = storage_width / 4, grid_height = storage_height / 4;
    std::vector<uint32_t> column_offsets(columns);
    for (uint32_t x = 0; x < columns; ++x) column_offsets[x] = morton_index(x, 0, grid_width, grid_height);
    for (uint32_t y = 0; y < rows; ++y) {
        // Morton bits of x and y never overlap, so the address is the OR of the row's and the column's parts.
        const uint32_t row = morton_index(0, y, grid_width, grid_height);
        for (uint32_t x = 0; x < columns; ++x) {
            const uint8_t* block = src + (size_t(y) * columns + x) * block_bytes;
            uint8_t* target = dst + size_t(row | column_offsets[x]) * block_bytes;
            if (format == TextureFormat::BC2) normalize_ubc2_block(block, target);
            else std::memcpy(target, block, block_bytes);
        }
    }
}

uint64_t swizzled_level_bytes(const TextureDesc& desc, uint32_t level) {
    if (level >= desc.mip_levels || desc.format == TextureFormat::D24S8) return 0;
    const uint32_t padded_width = padded_extent(desc.width), padded_height = padded_extent(desc.height);
    if (desc.format == TextureFormat::RGBA8)
        return uint64_t(std::max(padded_width >> level, 1u)) * std::max(padded_height >> level, 1u) * 4;
    const uint32_t storage_width = std::max(padded_width >> level, 4u), storage_height = std::max(padded_height >> level, 4u);
    const uint32_t block_bytes = desc.format == TextureFormat::BC1 ? 8 : 16;
    return uint64_t(storage_width / 4) * (storage_height / 4) * block_bytes;
}

uint64_t swizzled_texture_bytes(const TextureDesc& desc) {
    uint64_t total = 0;
    for (uint32_t level = 0; level < desc.mip_levels; ++level) total += swizzled_level_bytes(desc, level);
    return total;
}

uint32_t linear_target_stride(uint32_t width) { return (width + 7) & ~7u; }

} // namespace rhi::gxm::m17
