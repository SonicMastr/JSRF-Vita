#pragma once
// The alpha scan and the alpha grid as they were before they were made cheaper (M30r-H): the reference that
// test_texture_alpha.cpp holds the port's versions to, bit for bit. Texel alphas are read by alpha.h's
// block_texel_alpha, which has tests of its own.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "alpha.h"
#include "region.h"

namespace alpha_reference {

using jet2::gxm::AlphaGrid;
using jet2::gxm::block_texel_alpha;

constexpr uint32_t kCells = AlphaGrid::kCells;

uint8_t min_alpha_bgra8(const uint8_t* data, uint32_t width, uint32_t height, uint32_t row_pitch) {
    uint8_t smallest = 255;
    for (uint32_t y = 0; y < height && smallest != 0; ++y) {
        const uint8_t* row = data + static_cast<size_t>(y) * row_pitch;
        for (uint32_t x = 0; x < width; ++x)
            if (row[4 * x + 3] < smallest) smallest = row[4 * x + 3];
    }
    return smallest;
}

namespace {

// Calls `block(bytes)` for every 4x4 block of a level until it has found 0.
template <typename Block>
uint8_t smallest_of_blocks(const uint8_t* blocks, uint32_t width, uint32_t height, uint32_t row_pitch,
                           uint32_t block_bytes, Block block) {
    uint8_t smallest = 255;
    for (uint32_t y = 0; y < (height + 3) / 4 && smallest != 0; ++y) {
        const uint8_t* row = blocks + static_cast<size_t>(y) * row_pitch;
        for (uint32_t x = 0; x < (width + 3) / 4 && smallest != 0; ++x) {
            const uint8_t alpha = block(row + static_cast<size_t>(x) * block_bytes);
            if (alpha < smallest) smallest = alpha;
        }
    }
    return smallest;
}

}  // namespace

// Three-colour mode (colour0 <= colour1) has index 3 = transparent black.
uint8_t min_alpha_bc1(const uint8_t* blocks, uint32_t width, uint32_t height, uint32_t row_pitch) {
    return smallest_of_blocks(blocks, width, height, row_pitch, 8, [](const uint8_t* b) -> uint8_t {
        if ((b[0] | b[1] << 8) > (b[2] | b[3] << 8)) return 255;
        uint32_t indices;
        std::memcpy(&indices, b + 4, 4);
        return (indices & indices >> 1 & 0x55555555u) != 0 ? 0 : 255;
    });
}

// Four bits of alpha a texel.
uint8_t min_alpha_bc2(const uint8_t* blocks, uint32_t width, uint32_t height, uint32_t row_pitch) {
    return smallest_of_blocks(blocks, width, height, row_pitch, 16, [](const uint8_t* b) {
        uint8_t smallest = 15;
        for (int i = 0; i < 8; ++i) {
            if ((b[i] & 15) < smallest) smallest = b[i] & 15;
            if ((b[i] >> 4) < smallest) smallest = static_cast<uint8_t>(b[i] >> 4);
        }
        return static_cast<uint8_t>(smallest * 17);
    });
}

// Two endpoints and a 3-bit index a texel: eight values when a0 > a1, else six with 0 and 255.
uint8_t min_alpha_bc3(const uint8_t* blocks, uint32_t width, uint32_t height, uint32_t row_pitch) {
    return smallest_of_blocks(blocks, width, height, row_pitch, 16, [](const uint8_t* b) {
        const int a0 = b[0], a1 = b[1];
        uint64_t indices = 0;
        std::memcpy(&indices, b + 2, 6);
        int smallest = 255;
        for (int i = 0; i < 16; ++i) {
            const int n = static_cast<int>(indices >> (3 * i)) & 7;
            int value;
            if (n == 0) value = a0;
            else if (n == 1) value = a1;
            else if (a0 > a1) value = ((8 - n) * a0 + (n - 1) * a1) / 7;
            else value = n == 6 ? 0 : n == 7 ? 255 : ((6 - n) * a0 + (n - 1) * a1) / 5;
            if (value < smallest) smallest = value;
        }
        return static_cast<uint8_t>(smallest);
    });
}

uint32_t zero_alpha_texels(gpu::Format format, const uint8_t* data, uint32_t width, uint32_t height,
                           uint32_t row_pitch) {
    uint32_t zero = 0;
    if (format == gpu::FORMAT_BGRA8) {
        for (uint32_t y = 0; y < height; ++y)
            for (uint32_t x = 0; x < width; ++x) zero += data[static_cast<size_t>(y) * row_pitch + 4 * x + 3] == 0;
        return zero;
    }
    const uint32_t block_bytes = format == gpu::FORMAT_BC1 ? 8 : 16;
    for (uint32_t y = 0; y < height; y += 4) {
        const uint8_t* row = data + static_cast<size_t>(y / 4) * row_pitch;
        for (uint32_t x = 0; x < width; x += 4) {
            const uint8_t* b = row + static_cast<size_t>(x / 4) * block_bytes;
            for (uint32_t i = 0; i < 16; ++i) {
                if (x + i % 4 >= width || y + i / 4 >= height) continue;
                if (format == gpu::FORMAT_BC1) {
                    if ((b[0] | b[1] << 8) <= (b[2] | b[3] << 8)) zero += (b[4 + i / 4] >> (2 * (i % 4)) & 3) == 3;
                } else if (format == gpu::FORMAT_BC2) {
                    zero += (b[i / 2] >> (4 * (i % 2)) & 15) == 0;
                } else {
                    uint64_t indices = 0;
                    std::memcpy(&indices, b + 2, 6);
                    const int n = static_cast<int>(indices >> (3 * i)) & 7, a0 = b[0], a1 = b[1];
                    const bool is_zero = n == 0 ? a0 == 0
                                         : n == 1 ? a1 == 0
                                         : a0 > a1 ? false
                                                   : n == 6 || (n < 6 && a0 == 0 && a1 == 0);
                    zero += is_zero;
                }
            }
        }
    }
    return zero;
}

// A texel of alpha 255 lowers no cell, and most texels of a texture are that: they are left before the two divisions,
// which the Cortex-A9 does in software (a 512 by 512 texture has 262,144 texels, and a grid is built at every load).
void lower(AlphaGrid& grid, uint32_t x, uint32_t y, uint32_t width, uint32_t height, uint8_t alpha) {
    if (alpha == 255) return;
    uint8_t& cell = grid.smallest[y * kCells / height][x * kCells / width];
    cell = std::min(cell, alpha);
}

// floor(a / b) for b > 0: C++ rounds the quotient of a negative a towards zero.
int32_t floor_div(int32_t a, int32_t b) { return a >= 0 ? a / b : -((b - 1 - a) / b); }

// floor(x) for a small x, without a call into libm: the conversion truncates, which rounds a negative x up.
int32_t floor_of(float x) {
    const int32_t truncated = static_cast<int32_t>(x);
    return x < static_cast<float>(truncated) ? truncated - 1 : truncated;
}

// The cells `first` to `last` of one axis, one bit each. A cell past an edge is that of the other side.
uint32_t wrapped_cells(int32_t first, int32_t last) {
    constexpr uint32_t all = (1u << kCells) - 1;
    const int32_t count = last - first + 1;
    if (count >= static_cast<int32_t>(kCells)) return all;
    const uint32_t bits = (1u << count) - 1;
    const uint32_t at = static_cast<uint32_t>(first) % kCells;   // right for a negative first: 16 divides 2^32
    return (bits << at | bits >> (kCells - at)) & all;
}

// The cells of one axis, one bit each, where a sample can read texel `x` of a level of `size` texels. With the margin
// (fold_alpha_level) the sample's coordinate is in [(x - 1.5) / size, (x + 2.5) / size), and a cell is 1/16 wide. The
// last cell is taken whole even when the range ends at its start.
uint32_t cells_reading(uint32_t x, uint32_t size) {
    const int32_t cells = static_cast<int32_t>(kCells);
    const int32_t texel = static_cast<int32_t>(x), texels = static_cast<int32_t>(size);
    const int32_t first = floor_div((2 * texel - 3) * (cells / 2), texels);
    const int32_t last = floor_div((2 * texel + 5) * (cells / 2), texels);
    return wrapped_cells(first, last);
}

void lower_cells(AlphaGrid& grid, uint32_t rows, uint32_t columns, uint8_t alpha) {
    for (uint32_t row = 0; row < kCells; ++row) {
        if ((rows >> row & 1) == 0) continue;
        for (uint32_t column = 0; column < kCells; ++column)
            if (columns >> column & 1) grid.smallest[row][column] = std::min(grid.smallest[row][column], alpha);
    }
}

bool build_alpha_grid(AlphaGrid& grid, gpu::Format format, const uint8_t* data, uint32_t width, uint32_t height,
                      uint32_t row_pitch) {
    if (width == 0 || height == 0) return false;
    std::memset(grid.smallest, 255, sizeof grid.smallest);
    if (format == gpu::FORMAT_BGRA8) {
        for (uint32_t y = 0; y < height; ++y)
            for (uint32_t x = 0; x < width; ++x)
                lower(grid, x, y, width, height, data[static_cast<size_t>(y) * row_pitch + 4 * x + 3]);
        return true;
    }
    uint8_t (*block_min)(const uint8_t*, uint32_t, uint32_t, uint32_t) =
        format == gpu::FORMAT_BC1 ? &min_alpha_bc1 : format == gpu::FORMAT_BC2 ? &min_alpha_bc2
        : format == gpu::FORMAT_BC3 ? &min_alpha_bc3 : nullptr;
    if (block_min == nullptr) return false;
    const uint32_t block_bytes = format == gpu::FORMAT_BC1 ? 8 : 16;
    for (uint32_t y = 0; y < height; y += 4) {
        const uint8_t* row = data + static_cast<size_t>(y / 4) * row_pitch;
        for (uint32_t x = 0; x < width; x += 4) {
            const uint8_t alpha = block_min(row + static_cast<size_t>(x / 4) * block_bytes, 4, 4, block_bytes);
            // every cell a texel of the block is in gets the block's smallest
            for (uint32_t i = 0; i < 16; ++i)
                if (x + i % 4 < width && y + i / 4 < height) lower(grid, x + i % 4, y + i / 4, width, height, alpha);
        }
    }
    return true;
}

bool fold_alpha_level(AlphaGrid& grid, gpu::Format format, const uint8_t* data, uint32_t width, uint32_t height,
                      uint32_t row_pitch) {
    if (width == 0 || height == 0) return false;
    const auto fold = [&grid, width, height](uint32_t x, uint32_t y, uint8_t alpha) {
        if (alpha != 255) lower_cells(grid, cells_reading(y, height), cells_reading(x, width), alpha);
    };
    if (format == gpu::FORMAT_BGRA8) {
        for (uint32_t y = 0; y < height; ++y)
            for (uint32_t x = 0; x < width; ++x) fold(x, y, data[static_cast<size_t>(y) * row_pitch + 4 * x + 3]);
        return true;
    }
    if (format != gpu::FORMAT_BC1 && format != gpu::FORMAT_BC2 && format != gpu::FORMAT_BC3) return false;
    const uint32_t block_bytes = format == gpu::FORMAT_BC1 ? 8 : 16;
    for (uint32_t y = 0; y < height; y += 4) {
        const uint8_t* row = data + static_cast<size_t>(y / 4) * row_pitch;
        for (uint32_t x = 0; x < width; x += 4) {
            const uint8_t* block = row + static_cast<size_t>(x / 4) * block_bytes;
            for (uint32_t i = 0; i < 16; ++i) {
                const uint32_t texel_x = x + i % 4, texel_y = y + i / 4;
                if (texel_x < width && texel_y < height) fold(texel_x, texel_y, block_texel_alpha(format, block, i));
            }
        }
    }
    return true;
}

}  // namespace alpha_reference
