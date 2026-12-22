#pragma once
// Writes a texture's storage (texture_formats.h) from D3D-style source rows: Morton order for swizzled levels, block
// order for UBC, a box filter for generated mips. Every function writes only into the caller's destination (which is
// uncached GPU memory on the Vita: written sequentially per tile, never read back), so a worker thread on another core
// can run it. The source is read-only.
//
// BGRA8 needs no channel swap: U8U8U8U8_ARGB (Graphics guide 6.3) reads D3D's B,G,R,A bytes as they are.
#include <cstdint>
#include <string>
#include <vector>

#include "texture_formats.h"

namespace jet2gxm {

// Position of (x, y) in a swizzled width x height (both powers of two) grid: y's bit first, then x's, the rest of the
// longer side packed (copied from libs/rhi/src/gxm/m17/texture_layout.cpp, itself from the SDK's swizzle.cpp).
uint32_t morton_index(uint32_t x, uint32_t y, uint32_t width, uint32_t height);

// One whole level: `dst` is the level's first byte (plan.level[level].offset), `row_pitch` the source's bytes per row
// of texels or of blocks.
void convert_level(const TexturePlan& plan, uint32_t level, const void* src, uint32_t row_pitch, uint8_t* dst);

struct Region {
    uint32_t x, y, width, height;   // texels of the level
};
// Writes a rectangle of a level that already holds data. `dst` is the level's first byte; `src` the rectangle's first
// row. Compressed levels take whole blocks. The GPU must not be reading the level (TextureStore::can_write).
bool convert_region(const TexturePlan& plan, uint32_t level, const Region& region, const void* src, uint32_t row_pitch,
                    uint8_t* dst, std::string& err);

struct ConvertScratch {
    std::vector<uint8_t> level[2];   // linear copies of generated mips, in cached memory; reused between calls
};
// The whole image from D3D's subresource array (gpu::SubData: faces first, each with plan.supplied_levels levels) into
// `dst` (plan.bytes). A null `data` zeroes the image. A volume texture uses the first slice of each level.
bool convert_image(const TexturePlan& plan, const gpu::SubData* data, uint8_t* dst, ConvertScratch& scratch,
                   std::string& err);

// The two inner loops, in portable C++ and in NEON (textures_convert_neon.cpp); the build picks NEON where the target
// has it. Exposed so a test can compare them.
namespace portable {
// width and height are multiples of 4; `dst` is the swizzled level.
void swizzle_bgra8_tiles(const uint8_t* src, uint32_t row_pitch, uint32_t width, uint32_t height, uint8_t* dst);
// dst_width pixels, each the rounded mean of 2x2 pixels of the rows.
void halve_rows(const uint8_t* row0, const uint8_t* row1, uint32_t dst_width, uint8_t* out);
}  // namespace portable
namespace neon {
void swizzle_bgra8_tiles(const uint8_t* src, uint32_t row_pitch, uint32_t width, uint32_t height, uint8_t* dst);
void halve_rows(const uint8_t* row0, const uint8_t* row1, uint32_t dst_width, uint8_t* out);
}  // namespace neon

}  // namespace jet2gxm
