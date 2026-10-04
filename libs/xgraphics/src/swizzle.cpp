// Morton swizzle (spec M3b §4.1; the rule is in xgraphics.h).
#include "xgraphics/xgraphics.h"

#include <cstring>
#include <vector>

namespace xgraphics {
namespace {

// The output bits x and y own in a width x height surface: xemu's generate_swizzle_masks. At each size bit, x takes
// the next output bit if x still has that bit, then y does. size_bit is 64-bit so the loop cannot wrap.
void swizzle_masks(uint32_t width, uint32_t height, uint32_t& x_mask, uint32_t& y_mask) {
    x_mask = 0;
    y_mask = 0;
    uint32_t out_bit = 1;
    for (uint64_t size_bit = 1; size_bit < width || size_bit < height; size_bit <<= 1) {
        if (size_bit < width) {
            x_mask |= out_bit;
            out_bit <<= 1;
        }
        if (size_bit < height) {
            y_mask |= out_bit;
            out_bit <<= 1;
        }
    }
}

// Spreads the bits of `value`, lowest first, over the set bits of `mask`, lowest first (what the x86 PDEP
// instruction does).
uint32_t deposit_bits(uint32_t value, uint32_t mask) {
    uint32_t result = 0;
    for (uint32_t value_bit = 1; mask != 0; value_bit <<= 1) {
        const uint32_t lowest = mask & (~mask + 1);   // the lowest set bit of mask
        if (value & value_bit) result |= lowest;
        mask &= mask - 1;                             // drop that bit
    }
    return result;
}

}  // namespace

uint32_t swizzle_offset(uint32_t x, uint32_t y, uint32_t width, uint32_t height) {
    uint32_t x_mask, y_mask;
    swizzle_masks(width, height, x_mask, y_mask);
    return deposit_bits(x, x_mask) | deposit_bits(y, y_mask);
}

void unswizzle_rect(const void* swizzled, uint32_t width, uint32_t height, uint32_t bytes_per_pixel, void* linear,
                    uint32_t linear_pitch) {
    uint32_t x_mask, y_mask;
    swizzle_masks(width, height, x_mask, y_mask);
    // The two masks share no bit, so offset(x, y) = offset(x, 0) | offset(0, y): one table for the columns, one
    // deposit per row.
    std::vector<uint32_t> column_offset(width);
    for (uint32_t x = 0; x < width; ++x) column_offset[x] = deposit_bits(x, x_mask);
    const auto* src = static_cast<const uint8_t*>(swizzled);
    auto* dst = static_cast<uint8_t*>(linear);
    for (uint32_t y = 0; y < height; ++y) {
        const uint32_t row_offset = deposit_bits(y, y_mask);
        uint8_t* row = dst + size_t(y) * linear_pitch;
        for (uint32_t x = 0; x < width; ++x) {
            const size_t texel = size_t(column_offset[x] | row_offset);
            std::memcpy(row + size_t(x) * bytes_per_pixel, src + texel * bytes_per_pixel, bytes_per_pixel);
        }
    }
}

}  // namespace xgraphics
