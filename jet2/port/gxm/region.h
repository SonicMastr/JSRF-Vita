// The region certificate: a draw whose texture has some texels of alpha 0 still passes its alpha test when every texel
// it can read is opaque enough, and one whose texture has alpha below 255 somewhere can still be drawn without blending
// when every texel it can read is 255. The texels it can read are bounded twice, both for kept geometry whose vertex
// program hands an attribute through as the coordinates (M27-D3 of the older renderer bounds the same way):
// - by the box of all the draw's texture coordinates;
// - by the cells of the alpha grid that the coordinates of each triangle's own box fall in, which is finer where the
//   triangles lie around a hole of the texture that the one box covers.
// alpha.h does the proof with the smallest alpha found here.
#pragma once

#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

#include "gpu.h"
#include "source_text.h"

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

// The box of a set of coordinates. `known` is false where a coordinate is not a finite number. `two_floats` says that
// every vertex's z is 0 and w is 1, as the fetch fills them for an attribute of two floats; it is looked at only where
// the vertices are float4s (`stride_floats` of 4 or more).
struct CoordinateBox {
    float u0 = 0, v0 = 0, u1 = 0, v1 = 0;
    bool known = false;
    bool two_floats = false;
};
CoordinateBox coordinate_box(const float* uv, uint32_t stride_floats, uint32_t count);

// The smallest alpha, 0 to 255, a bilinear sample inside `box` (normalised coordinates) can return. `wrap_u`,
// `wrap_v`: the coordinate repeats; otherwise it is clamped to the edge. One texel of margin on each side.
uint8_t region_min_alpha(const AlphaGrid& grid, uint32_t width, uint32_t height, const CoordinateBox& box, bool wrap_u,
                         bool wrap_v);

// A set of an AlphaGrid's cells: bit `column` of rows[row].
struct CellSet {
    uint16_t rows[AlphaGrid::kCells] = {};
};

// The triangles a draw makes of a geometry's indices: those of a triangle list, those of a strip, or none that count
// (lines, points, and wireframe, which draws the edges of triangles of no area too). A geometry is kept before its draws
// say which, so it has cells for a list and for a strip.
enum class CellOrder : uint8_t { kNone, kList, kStrip };
// The triangles a draw makes of its kept geometry's indices: the sink draws them all, in this topology.
inline CellOrder cell_order(const gpu::State& state) {
    if (state.wireframe) return CellOrder::kNone;   // the edges of a triangle of no area are drawn too
    if (state.topology == gpu::TOPOLOGY_TRIANGLES) return CellOrder::kList;
    return state.topology == gpu::TOPOLOGY_TRIANGLE_STRIP ? CellOrder::kStrip : CellOrder::kNone;
}

// The smallest side, in texels, of a texture that the triangles' cells hold for: their margin is 2.5 texels of such a
// texture, which is at least 2.5 texels of any larger one. One class, since a second would double the cells a geometry
// keeps: the title's textures that keep the test are 256 and 512 square.
constexpr uint32_t kCellsSmallestSide = 256;

// The cells that one float4 slot of a kept geometry's vertices, read as texture coordinates, can fall in, for one order
// of its indices: each triangle by its own box.
struct TriangleCells {
    uint8_t slot = 0;
    CellOrder order = CellOrder::kNone;
    CellSet cells;
};

// The TriangleCells of a geometry, only where they say more than the slot's box. `vertices` are `vertex_count` vertices
// of `slots` float4s, `stride_floats` floats apart; `boxes` is the coordinate_box of each slot; `indices` are drawn
// whole. Empty where an index names no vertex. Only the slots that look like a texture coordinate of two floats, within
// [-8, 8], are walked (a filter for cost: the others keep the box's answer). `walked`, if given, gets `slots` counts:
// the windows of three indices looked at for each slot, for the cost test.
std::vector<TriangleCells> triangle_cells(const float* vertices, uint32_t stride_floats, uint32_t slots,
                                          uint32_t vertex_count, const uint32_t* indices, uint32_t index_count,
                                          const CoordinateBox* boxes, uint32_t* walked = nullptr);

// The two smallest alphas that a sample of one texture unit's draw can return: by the box of its coordinates
// (region_min_alpha), and by that box and its triangles' cells together, which is never less. Where the cells cannot be
// used, both are the box's.
struct RegionBounds {
    uint8_t box = 0, triangles = 0;
};

// The last answer for one texture unit of a kept geometry: the same draw comes every frame, and the walk over the
// cells costs the device layer's thread a microsecond or two each time. Everything the answer depends on that can
// differ is compared: the grid by its serial (a new texture, or a replaced content, brings a new grid; the texture's
// size is fixed with it), the geometry's box and cells by their slot and order (the memo lives in the geometry, whose
// boxes and cells never change), the texture scale by its bits, and the wrap.
struct RegionMemo {
    uint32_t grid = 0;                   // AlphaGrid::serial; 0: empty
    uint32_t scale_u = 0, scale_v = 0;   // the bits of textureScale[unit].xy
    uint8_t slot = 0, wrap = 0;
    CellOrder order = CellOrder::kNone;
    RegionBounds smallest;
};
// Both bounds of a draw, remembered in `memo`. `box` is that of the slot, `cells` are the geometry's and `order` how the
// draw makes triangles of its indices. The scale is not negative; the cells are used only where it is 1 on both axes.
RegionBounds remembered_min_alpha(RegionMemo& memo, const AlphaGrid& grid, uint32_t width, uint32_t height,
                                  const CoordinateBox& box, uint32_t slot, float scale_u, float scale_v, bool wrap_u,
                                  bool wrap_v, const std::vector<TriangleCells>& cells, CellOrder order);

// Of each texture coordinate set, the attribute (n of ATTRn) whose x and y a vertex program hands through unchanged,
// with w 1; -1 when the set is anything else.
std::array<int8_t, 4> coordinate_attributes(const SourceLines& vertex_source);

}  // namespace jet2::gxm
