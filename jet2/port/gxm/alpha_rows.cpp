#include "alpha_rows.h"

#include <algorithm>
#include <cstring>

namespace jet2::gxm {

namespace portable {

void lower_column(const uint8_t* values, uint32_t count, uint8_t* column) {
    for (uint32_t i = 0; i < count; ++i) column[i] = std::min(column[i], values[i]);
}

void lower_column_bgra8(const uint8_t* row, uint32_t width, uint8_t* column) {
    for (uint32_t i = 0; i < width; ++i) column[i] = std::min(column[i], row[4 * i + 3]);
}

uint8_t smallest_alpha_bgra8(const uint8_t* row, uint32_t width) {
    uint8_t smallest = 255;
    for (uint32_t i = 0; i < width; ++i) smallest = std::min(smallest, row[4 * i + 3]);
    return smallest;
}

uint32_t zero_alphas_bgra8(const uint8_t* row, uint32_t width) {
    uint32_t zero = 0;
    for (uint32_t i = 0; i < width; ++i) zero += row[4 * i + 3] == 0;
    return zero;
}

bool transparent_in_bc1(const uint8_t* blocks, uint32_t count) {
    for (uint32_t i = 0; i < count; ++i, blocks += 8) {
        if ((blocks[0] | blocks[1] << 8) > (blocks[2] | blocks[3] << 8)) continue;
        uint32_t indices;
        std::memcpy(&indices, blocks + 4, 4);
        if ((indices & indices >> 1 & 0x55555555u) != 0) return true;
    }
    return false;
}

}  // namespace portable

void block_alphas(gpu::Format format, const uint8_t* b, uint8_t (&alphas)[16]) {
    if (format == gpu::FORMAT_BC1) {
        // four colours (colour0 > colour1) are all opaque; three leave index 3 transparent black
        if ((b[0] | b[1] << 8) > (b[2] | b[3] << 8)) {
            std::memset(alphas, 255, sizeof alphas);
            return;
        }
        uint32_t indices;
        std::memcpy(&indices, b + 4, 4);
        for (uint32_t i = 0; i < 16; ++i) alphas[i] = (indices >> (2 * i) & 3) == 3 ? 0 : 255;
    } else if (format == gpu::FORMAT_BC2) {
        for (uint32_t i = 0; i < 8; ++i) {
            alphas[2 * i] = static_cast<uint8_t>((b[i] & 15) * 17);
            alphas[2 * i + 1] = static_cast<uint8_t>((b[i] >> 4) * 17);
        }
    } else {
        // BC3: eight values when a0 > a1, else six with 0 and 255; the divisions are by constants
        const uint32_t a0 = b[0], a1 = b[1];
        uint8_t palette[8];
        palette[0] = static_cast<uint8_t>(a0);
        palette[1] = static_cast<uint8_t>(a1);
        if (a0 > a1) {
            for (uint32_t n = 2; n < 8; ++n) palette[n] = static_cast<uint8_t>(((8 - n) * a0 + (n - 1) * a1) / 7);
        } else {
            for (uint32_t n = 2; n < 6; ++n) palette[n] = static_cast<uint8_t>(((6 - n) * a0 + (n - 1) * a1) / 5);
            palette[6] = 0;
            palette[7] = 255;
        }
        // two runs of eight 3-bit indices, three bytes each
        for (uint32_t half = 0; half < 2; ++half) {
            const uint8_t* at = b + 2 + 3 * half;
            const uint32_t indices = at[0] | at[1] << 8 | static_cast<uint32_t>(at[2]) << 16;
            for (uint32_t i = 0; i < 8; ++i) alphas[8 * half + i] = palette[indices >> (3 * i) & 7];
        }
    }
}

}  // namespace jet2::gxm
