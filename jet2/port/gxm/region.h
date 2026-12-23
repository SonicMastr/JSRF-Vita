// The region certificate: a draw whose texture has some texels of alpha 0 still passes its alpha test when every texel
// it can read is opaque enough. The texels it can read are bounded by the box of the draw's texture coordinates, known
// for kept geometry whose vertex program hands an attribute through as the coordinates (M27-D3 of the older renderer
// bounds the same way). alpha.h does the proof with the smallest alpha found here.
#pragma once

#include <cstdint>
#include <string_view>

#include "gpu.h"

namespace jet2::gxm {

// The smallest alpha of a single-level texture's texels in each of 16x16 equal cells.
struct AlphaGrid {
    static constexpr uint32_t kCells = 16;
    uint8_t smallest[kCells][kCells];   // [row][column]; a cell without a texel holds 255
};
// For BGRA8 and the BC formats; false for any other.
bool build_alpha_grid(AlphaGrid& grid, gpu::Format format, const uint8_t* data, uint32_t width, uint32_t height,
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

// The attribute (n of ATTRn) whose x and y a vertex program hands through unchanged as texture coordinate set `set`,
// with w 1; -1 when the set is anything else.
int coordinate_attribute(std::string_view vertex_hlsl, int set);

}  // namespace jet2::gxm
