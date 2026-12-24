#pragma once
// A level of a swizzled Xbox texture as BGRA8, in one pass: what Jet2's Unswizzle and Convert (host/textures.cpp) make
// of it through a second buffer. jet2/port/device/device_patches.py puts it in their place for the formats below; the
// rest of Jet2's conversions stay. tests/device_cost compares it with Jet2's own functions, taken from the clone.
//
// Formats (Jet2's numbers): 0x02 A1R5G5B5, 0x03 X1R5G5B5, 0x04 A4R4G4B4, 0x05 R5G6B5, 0x06 A8R8G8B8, 0x07 X8R8G8B8.
// Swizzled means a texel's place interleaves the bits of x and y, x's bit first, each while its side has bits left, so
// a level of at least 4 by 4 is 4x4 tiles of 16 texels in a row, which the NEON form takes a tile at a time.
#include <cstdint>

namespace jet2gxm {

// Whether convert_xbox_swizzled takes a level of this format and size (both sides a power of two).
bool xbox_swizzled_convertible(uint32_t format, uint32_t width, uint32_t height);

// `src` is the level's swizzled texels; `out` gets width * height pixels of BGRA8, row by row, every one written.
void convert_xbox_swizzled(uint32_t format, const void* src, uint32_t width, uint32_t height, uint32_t* out);

// The tile loop of a level of at least 4 by 4, in plain code and in NEON (xbox_texels_neon.cpp).
namespace portable {
void convert_xbox_tiles(uint32_t format, const void* src, uint32_t width, uint32_t height, uint32_t* out);
}
namespace neon {
void convert_xbox_tiles(uint32_t format, const void* src, uint32_t width, uint32_t height, uint32_t* out);
}

// The bits of a place that hold each coordinate. The two take turns, x first, while both sides have bits left; what
// remains is the longer side's.
struct Interleaved {
    uint32_t x, y;
};
constexpr Interleaved interleaved(uint32_t columns, uint32_t rows) {
    const uint32_t shorter = columns < rows ? columns : rows;
    const uint32_t turns = shorter * shorter - 1, all = columns * rows - 1;
    const uint32_t remains = all & ~turns;
    return {(turns & 0x55555555u) | (columns > rows ? remains : 0), (turns & 0xAAAAAAAAu) | (rows > columns ? remains : 0)};
}

// Calls cell(place, column, row) for every cell of a swizzled grid, row by row. Both sides are powers of two.
template <typename Cell>
void for_each_place(uint32_t columns, uint32_t rows, Cell&& cell) {
    const Interleaved bits = interleaved(columns, rows);
    // counts within the bits of a mask: subtracting the mask adds one that carries over the bits outside it
    const auto next = [](uint32_t place, uint32_t mask) { return (place - mask) & mask; };
    uint32_t down = 0;
    for (uint32_t row = 0; row < rows; ++row) {
        uint32_t along = 0;
        for (uint32_t column = 0; column < columns; ++column) {
            cell(down | along, column, row);
            along = next(along, bits.x);
        }
        down = next(down, bits.y);
    }
}

// The places of the tiles of a level of width * height texels (at least 4 by 4): calls tile(index, x, y) for each,
// `index` the tile's place in the swizzled source (16 texels) and x, y its corner.
template <typename Tile>
void for_each_tile(uint32_t width, uint32_t height, Tile&& tile) {
    for_each_place(width / 4, height / 4,
                   [&](uint32_t place, uint32_t column, uint32_t row) { tile(place, column * 4, row * 4); });
}

}  // namespace jet2gxm
