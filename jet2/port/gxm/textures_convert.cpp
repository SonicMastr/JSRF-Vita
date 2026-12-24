#include "textures_convert.h"

#include <algorithm>
#include <cstring>

#include "prefetch.h"

#if defined(__ARM_NEON) || defined(JET2GXM_NEON_SHIM)
#define JET2GXM_KERNELS neon
#else
#define JET2GXM_KERNELS portable
#endif

namespace jet2gxm {

uint32_t morton_index(uint32_t x, uint32_t y, uint32_t width, uint32_t height) {
    uint32_t result = 0, output_bit = 1;
    for (uint32_t bit = 1; bit < width || bit < height; bit *= 2) {
        if (bit < height) {
            if (y & bit) result |= output_bit;
            output_bit *= 2;
        }
        if (bit < width) {
            if (x & bit) result |= output_bit;
            output_bit *= 2;
        }
    }
    return result;
}

namespace {

// The bits of a Morton index that belong to x and to y. Adding one to x inside its own bits is (m - mask) & mask,
// which walks the columns without recomputing the index.
struct MortonMasks {
    uint32_t x, y;
};
MortonMasks masks_of(uint32_t grid_width, uint32_t grid_height) {
    return {morton_index(grid_width - 1, 0, grid_width, grid_height),
            morton_index(0, grid_height - 1, grid_width, grid_height)};
}
inline uint32_t next_in(uint32_t value, uint32_t mask) { return (value - mask) & mask; }

void swizzle_texels(const uint8_t* src, uint32_t pitch, uint32_t width, uint32_t height, uint8_t* dst) {
    const MortonMasks mask = masks_of(width, height);
    uint32_t row = 0;
    for (uint32_t y = 0; y < height; ++y, row = next_in(row, mask.y)) {
        uint32_t column = 0;
        for (uint32_t x = 0; x < width; ++x, column = next_in(column, mask.x))
            std::memcpy(dst + size_t(row | column) * 4, src + size_t(y) * pitch + size_t(x) * 4, 4);
    }
}

// DXT3 and DXT5 decode their colour half with four colours whatever the endpoints' order. The SGX picks the
// three-colour palette when c0 <= c1 (our M16-D8 device finding, libs/rhi/src/gxm/m17/texture_layout.cpp), so swap the
// endpoints and flip selector bit zero (0<->1, 2<->3). Equal endpoints make every colour the same: selector zero.
// The two words of the half: the endpoints (c0 below c1's 16 bits), then the 16 two-bit selectors.
inline void four_colour_block(const uint8_t* src, uint8_t* dst) {
    uint32_t endpoints, selectors;
    std::memcpy(&endpoints, src, 4);
    std::memcpy(&selectors, src + 4, 4);
    const uint32_t c0 = endpoints & 0xFFFF, c1 = endpoints >> 16;
    if (c0 == c1) {
        selectors = 0;
    } else if (c0 < c1) {
        endpoints = c0 << 16 | c1;
        selectors ^= 0x55555555;
    }
    std::memcpy(dst, &endpoints, 4);
    std::memcpy(dst + 4, &selectors, 4);
}

// How one block of each kind is copied. All sizes are constants: each copy is a few loads and stores, not a call.
struct ColourBlock {
    static constexpr uint32_t kBytes = 8;
    static void copy(const uint8_t* src, uint8_t* dst) { std::memcpy(dst, src, 8); }
};
struct AlphaColourBlock {
    static constexpr uint32_t kBytes = 16;
    static void copy(const uint8_t* src, uint8_t* dst) {
        std::memcpy(dst, src, 8);   // alpha
        four_colour_block(src + 8, dst + 8);
    }
};

// Blocks of a compressed level: the block grid is swizzled, each block's bytes kept. A rectangle of blocks
// [first_x, first_x + count_x) x [first_y, ...) is written; src starts at the rectangle's first block. The indices are
// stepped, never computed a block: at a cut to a new scene this loop runs for half a million blocks.
template <class Block>
void copy_blocks(const LevelPlan& level, uint32_t first_x, uint32_t first_y, uint32_t count_x, uint32_t count_y,
                 const uint8_t* src, uint32_t pitch, uint8_t* dst) {
    constexpr uint32_t size = Block::kBytes;
    const uint32_t grid_width = level.storage_width / 4, grid_height = level.storage_height / 4;
    const MortonMasks mask = masks_of(grid_width, grid_height);
    const uint32_t first_column = morton_index(first_x, 0, grid_width, grid_height);
    uint32_t row = morton_index(0, first_y, grid_width, grid_height);
    // Two rows at once where the rectangle is made of whole 2x2 squares of blocks: a square's four blocks follow each
    // other in Morton order, (0,0) (0,1) (1,0) (1,1), so the writes go out in runs of 32 or 64 bytes. The memory
    // written is not cached (memory_vita.cpp), and a scattered write of 8 bytes costs it a transfer of its own.
    const bool squares = grid_width >= 2 && grid_height >= 2 && (first_x | first_y | count_x | count_y) % 2 == 0;
    if (squares) {
        for (uint32_t y = 0; y < count_y; y += 2, row = next_in(next_in(row, mask.y), mask.y)) {
            const uint8_t* upper = src + size_t(y) * pitch;
            const uint8_t* lower = upper + pitch;
            uint32_t column = first_column;
            for (uint32_t x = 0; x < count_x; x += 2, column = next_in(next_in(column, mask.x), mask.x)) {
                uint8_t* square = dst + size_t(row | column) * size;
                prefetch_ahead(upper);
                prefetch_ahead(lower);
                Block::copy(upper, square);
                Block::copy(lower, square + size);
                Block::copy(upper + size, square + size * 2);
                Block::copy(lower + size, square + size * 3);
                upper += size * 2;
                lower += size * 2;
            }
        }
        return;
    }
    for (uint32_t y = 0; y < count_y; ++y, row = next_in(row, mask.y)) {
        const uint8_t* from = src + size_t(y) * pitch;
        uint32_t column = first_column;
        for (uint32_t x = 0; x < count_x; ++x, column = next_in(column, mask.x), from += size) {
            prefetch_ahead(from);
            Block::copy(from, dst + size_t(row | column) * size);
        }
    }
}

void copy_blocks(const TexturePlan& plan, const LevelPlan& level, uint32_t first_x, uint32_t first_y, uint32_t count_x,
                 uint32_t count_y, const uint8_t* src, uint32_t pitch, uint8_t* dst) {
    const auto copy = plan.texel == TexelFormat::Ubc1 ? &copy_blocks<ColourBlock> : &copy_blocks<AlphaColourBlock>;
    copy(level, first_x, first_y, count_x, count_y, src, pitch, dst);
}

// The next mip of a tight or pitched BGRA8 image, written tight.
void halve_image(const uint8_t* src, uint32_t pitch, uint32_t width, uint32_t height, uint8_t* dst) {
    const uint32_t out_width = std::max(width / 2, 1u), out_height = std::max(height / 2, 1u);
    for (uint32_t y = 0; y < out_height; ++y) {
        const uint8_t* row0 = src + size_t(height > 1 ? y * 2 : 0) * pitch;
        const uint8_t* row1 = height > 1 ? row0 + pitch : row0;
        uint8_t* out = dst + size_t(y) * out_width * 4;
        if (width > 1) {
            JET2GXM_KERNELS::halve_rows(row0, row1, out_width, out);
        } else {
            for (int c = 0; c < 4; ++c) out[c] = uint8_t((row0[c] + row1[c] + 1) >> 1);
        }
    }
}

}  // namespace

namespace portable {

void swizzle_bgra8_tiles(const uint8_t* src, uint32_t pitch, uint32_t width, uint32_t height, uint8_t* dst) {
    // A 4x4 tile's 16 texels are consecutive in Morton order: (x0,y0) (x0,y1) (x1,y0) (x1,y1), then the 2x2 below,
    // then the two to the right. The tiles themselves follow the Morton order of the (width/4, height/4) grid.
    static const uint8_t order[16][2] = {{0, 0}, {0, 1}, {1, 0}, {1, 1}, {0, 2}, {0, 3}, {1, 2}, {1, 3},
                                         {2, 0}, {2, 1}, {3, 0}, {3, 1}, {2, 2}, {2, 3}, {3, 2}, {3, 3}};
    const MortonMasks mask = masks_of(width / 4, height / 4);
    uint32_t row = 0;
    for (uint32_t y = 0; y < height; y += 4, row = next_in(row, mask.y)) {
        uint32_t column = 0;
        for (uint32_t x = 0; x < width; x += 4, column = next_in(column, mask.x)) {
            uint8_t* tile = dst + size_t(row | column) * 64;
            for (int i = 0; i < 16; ++i)
                std::memcpy(tile + i * 4, src + size_t(y + order[i][1]) * pitch + size_t(x + order[i][0]) * 4, 4);
        }
    }
}

void halve_rows(const uint8_t* row0, const uint8_t* row1, uint32_t dst_width, uint8_t* out) {
    for (uint32_t x = 0; x < dst_width; ++x)
        for (int c = 0; c < 4; ++c)
            out[x * 4 + c] =
                uint8_t((row0[x * 8 + c] + row0[x * 8 + 4 + c] + row1[x * 8 + c] + row1[x * 8 + 4 + c] + 2) >> 2);
}

}  // namespace portable

void convert_level(const TexturePlan& plan, uint32_t index, const void* source, uint32_t pitch, uint8_t* dst) {
    const LevelPlan& level = plan.level[index];
    const uint8_t* src = static_cast<const uint8_t*>(source);
    if (plan.shape == TextureShape::Linear) {
        for (uint32_t y = 0; y < level.height; ++y) {
            uint8_t* out = dst + size_t(y) * plan.stride_bytes;
            std::memcpy(out, src + size_t(y) * pitch, size_t(level.width) * 4);
            std::memset(out + size_t(level.width) * 4, 0, plan.stride_bytes - size_t(level.width) * 4);
        }
    } else if (is_block_compressed(plan.texel)) {
        const uint32_t columns = (level.width + 3) / 4, rows = (level.height + 3) / 4;
        if (columns < level.storage_width / 4 || rows < level.storage_height / 4) std::memset(dst, 0, level.bytes);
        copy_blocks(plan, level, 0, 0, columns, rows, src, pitch, dst);
    } else if (level.width >= 4 && level.height >= 4) {
        JET2GXM_KERNELS::swizzle_bgra8_tiles(src, pitch, level.width, level.height, dst);
    } else {
        swizzle_texels(src, pitch, level.width, level.height, dst);
    }
}

bool convert_region(const TexturePlan& plan, uint32_t index, const Region& region, const void* source,
                    uint32_t pitch, uint8_t* dst, std::string& err) {
    if (index >= plan.levels) {
        err = "texture update: no level " + std::to_string(index);
        return false;
    }
    const LevelPlan& level = plan.level[index];
    if (region.width == 0 || region.height == 0 || region.x >= level.width || region.y >= level.height ||
        region.width > level.width - region.x || region.height > level.height - region.y) {
        err = "texture update: the region is outside the level";
        return false;
    }
    const uint8_t* src = static_cast<const uint8_t*>(source);
    if (is_block_compressed(plan.texel)) {
        const bool right = region.x + region.width == level.width, bottom = region.y + region.height == level.height;
        if (region.x % 4 || region.y % 4 || (region.width % 4 && !right) || (region.height % 4 && !bottom)) {
            err = "texture update: a compressed region must be whole 4x4 blocks";
            return false;
        }
        copy_blocks(plan, level, region.x / 4, region.y / 4, (region.width + 3) / 4, (region.height + 3) / 4, src,
                    pitch, dst);
    } else if (plan.shape == TextureShape::Linear) {
        for (uint32_t y = 0; y < region.height; ++y)
            std::memcpy(dst + size_t(region.y + y) * plan.stride_bytes + size_t(region.x) * 4, src + size_t(y) * pitch,
                        size_t(region.width) * 4);
    } else {
        for (uint32_t y = 0; y < region.height; ++y)
            for (uint32_t x = 0; x < region.width; ++x) {
                const uint32_t at = morton_index(region.x + x, region.y + y, level.width, level.height);
                std::memcpy(dst + size_t(at) * 4, src + size_t(y) * pitch + size_t(x) * 4, 4);
            }
    }
    return true;
}

bool convert_image(const TexturePlan& plan, const gpu::SubData* data, uint8_t* dst, ConvertScratch& scratch,
                   std::string& err) {
    if (data == nullptr) {
        std::memset(dst, 0, plan.bytes);
        return true;
    }
    for (uint32_t face = 0; face < plan.faces; ++face) {
        uint8_t* face_dst = dst + size_t(face) * plan.face_bytes;
        const gpu::SubData* levels = data + size_t(face) * plan.supplied_levels;
        const uint32_t supplied = plan.generate_mips ? 1 : plan.levels;
        for (uint32_t i = 0; i < supplied; ++i) {
            if (levels[i].data == nullptr) {
                err = "texture data: face " + std::to_string(face) + " level " + std::to_string(i) + " is missing";
                return false;
            }
            convert_level(plan, i, levels[i].data, levels[i].rowPitch, face_dst + plan.level[i].offset);
        }
        if (!plan.generate_mips) continue;

        // Each mip is filtered from the previous one, kept tight in cached memory: the destination is never read.
        const uint8_t* previous = static_cast<const uint8_t*>(levels[0].data);
        uint32_t pitch = levels[0].rowPitch;
        for (uint32_t i = 1; i < plan.levels; ++i) {
            const LevelPlan& above = plan.level[i - 1];
            const LevelPlan& level = plan.level[i];
            std::vector<uint8_t>& out = scratch.level[i & 1];
            out.resize(size_t(level.width) * level.height * 4);
            halve_image(previous, pitch, above.width, above.height, out.data());
            convert_level(plan, i, out.data(), level.width * 4, face_dst + level.offset);
            previous = out.data();
            pitch = level.width * 4;
        }
    }
    const size_t used = size_t(plan.face_bytes) * plan.faces;
    std::memset(dst + used, 0, plan.bytes - used);
    return true;
}

}  // namespace jet2gxm
