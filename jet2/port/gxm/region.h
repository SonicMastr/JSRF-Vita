// The region certificate: a draw whose texture has some texels of alpha 0 still passes its alpha test when every texel
// it can read is opaque enough. The texels it can read are bounded by the box of the draw's texture coordinates, known
// for kept geometry whose vertex program hands an attribute through as the coordinates (M27-D3 of the older renderer
// bounds the same way). alpha.h does the proof with the smallest alpha found here.
#pragma once

#include <cstdint>
#include <string_view>

#include "gpu.h"

namespace jet2::gxm {

// The smallest alpha a sample of a texture can return, by where the sample is: in each of 16x16 equal cells of the
// texture, the smallest alpha of the first level's texels there (build_alpha_grid), lowered by the texels of the
// further levels that a sample in the cell can read (fold_alpha_level).
struct AlphaGrid {
    static constexpr uint32_t kCells = 16;
    uint8_t smallest[kCells][kCells];   // [row][column]; a cell without a texel holds 255
    // Names this grid's content for a RegionMemo: the device numbers each texture's grid and never reuses a number.
    // A grid with 0 is never remembered.
    uint32_t serial = 0;
};
// For BGRA8 and the BC formats; false for any other.
bool build_alpha_grid(AlphaGrid& grid, gpu::Format format, const uint8_t* data, uint32_t width, uint32_t height,
                      uint32_t row_pitch);

// Lowers `grid` by one further level of its texture (`width` x `height` texels, the level's own size): each cell to the
// smallest alpha of the level's texels that a sample in the cell can read. Which level a sample reads is the GPU's
// choice, so a grid that has every level's texels holds for all of them. A texel is read from the coordinates whose
// two bilinear texels at that level, or the one before or after them, are it: the margin of region_min_alpha, at the
// level's size; past an edge those are the cells of the other side, for a texture that repeats. A level in blocks is
// read texel by texel, since a block of a small level covers many cells, and without the padding of a level smaller
// than a block. False for a format build_alpha_grid does not read.
bool fold_alpha_level(AlphaGrid& grid, gpu::Format format, const uint8_t* data, uint32_t width, uint32_t height,
                      uint32_t row_pitch);

// The box of a set of coordinates. `known` is false where a coordinate is not a finite number.
struct CoordinateBox {
    float u0 = 0, v0 = 0, u1 = 0, v1 = 0;
    bool known = false;
};
CoordinateBox coordinate_box(const float* uv, uint32_t stride_floats, uint32_t count);

// The smallest alpha, 0 to 255, a bilinear sample inside `box` (normalised coordinates) can return. `wrap_u`,
// `wrap_v`: the coordinate repeats; otherwise it is clamped to the edge. One texel of margin on each side.
uint8_t region_min_alpha(const AlphaGrid& grid, uint32_t width, uint32_t height, const CoordinateBox& box, bool wrap_u,
                         bool wrap_v);

// The last answer of region_min_alpha for one texture unit of a kept geometry: the same draw comes every frame, and the
// walk over the cells costs the game thread a microsecond or two each time. Everything the answer depends on that can
// differ is compared: the grid by its serial (a new texture, or a replaced content, brings a new grid; the texture's
// size is fixed with it), the geometry's box by its slot (the memo lives in the geometry, whose boxes never change), the
// texture scale by its bits, and the wrap.
struct RegionMemo {
    uint32_t grid = 0;                   // AlphaGrid::serial; 0: empty
    uint32_t scale_u = 0, scale_v = 0;   // the bits of textureScale[unit].xy
    uint8_t slot = 0, wrap = 0, smallest = 0;
};
// region_min_alpha of `box` times the scale (not negative), remembered in `memo`.
uint8_t remembered_min_alpha(RegionMemo& memo, const AlphaGrid& grid, uint32_t width, uint32_t height,
                             const CoordinateBox& box, uint32_t slot, float scale_u, float scale_v, bool wrap_u,
                             bool wrap_v);

// The attribute (n of ATTRn) whose x and y a vertex program hands through unchanged as texture coordinate set `set`,
// with w 1; -1 when the set is anything else.
int coordinate_attribute(std::string_view vertex_hlsl, int set);

}  // namespace jet2::gxm
