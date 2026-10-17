#include <doctest/doctest.h>
#include "gxm/m17/texture_layout.h"
#include <cstring>
#include <vector>

// M17-D7: the swizzled layouts the M17 renderer writes into the texture arena.
using namespace rhi;
using namespace rhi::gxm::m17;

namespace {
// Four distinct bytes per RGBA8 pixel, so a misplaced pixel is visible.
std::vector<uint8_t> numbered_pixels(uint32_t width, uint32_t height) {
    std::vector<uint8_t> pixels(size_t(width) * height * 4);
    for (size_t pixel = 0; pixel < size_t(width) * height; ++pixel)
        for (unsigned channel = 0; channel < 4; ++channel) pixels[pixel * 4 + channel] = uint8_t(pixel * 4 + channel + 1);
    return pixels;
}
uint32_t pixel_at(const std::vector<uint8_t>& image, uint32_t index) {
    uint32_t value; std::memcpy(&value, image.data() + size_t(index) * 4, 4); return value;
}
}

TEST_CASE("GXM M17 Morton RGBA8 copy takes Y's bit first, then X's, in a 4x4 image") {
    const auto source = numbered_pixels(4, 4);
    std::vector<uint8_t> destination(source.size(), 0xEE);
    morton_copy_rgba8(source.data(), 4, 4, destination.data());
    // Destination index bits, low to high: y0 x0 y1 x1.
    for (uint32_t y = 0; y < 4; ++y) for (uint32_t x = 0; x < 4; ++x) {
        const uint32_t index = (y & 1) | ((x & 1) << 1) | ((y & 2) << 1) | ((x & 2) << 2);
        CHECK(pixel_at(destination, index) == pixel_at(source, y * 4 + x));
    }
}
TEST_CASE("GXM M17 Morton RGBA8 copy packs the remaining bits of a rectangular image") {
    const auto source = numbered_pixels(8, 2);
    std::vector<uint8_t> destination(source.size(), 0xEE);
    morton_copy_rgba8(source.data(), 8, 2, destination.data());
    // Index bits, low to high: y0 x0 x1 x2 (the height has run out after one bit).
    for (uint32_t y = 0; y < 2; ++y) for (uint32_t x = 0; x < 8; ++x)
        CHECK(pixel_at(destination, y | (x << 1)) == pixel_at(source, y * 8 + x));
    // The transposed image: index bits y0 x0 y1 y2 (the width has run out after one bit).
    const auto tall = numbered_pixels(2, 8);
    std::vector<uint8_t> tall_out(tall.size(), 0xEE);
    morton_copy_rgba8(tall.data(), 2, 8, tall_out.data());
    for (uint32_t y = 0; y < 8; ++y) for (uint32_t x = 0; x < 2; ++x)
        CHECK(pixel_at(tall_out, (y & 1) | (x << 1) | ((y >> 1) << 2)) == pixel_at(tall, y * 2 + x));
}
TEST_CASE("GXM M17 Morton RGBA8 copy of one pixel is a plain copy") {
    const uint8_t source[4] = {1, 2, 3, 4}; uint8_t destination[4]{};
    morton_copy_rgba8(source, 1, 1, destination);
    CHECK(std::memcmp(source, destination, 4) == 0);
}

TEST_CASE("GXM M17 BC reorder round trips through the Morton block order") {
    for (const auto format : {TextureFormat::BC1, TextureFormat::BC2}) {
        const uint32_t block_bytes = format == TextureFormat::BC1 ? 8 : 16;
        // 16x8 pixels: a 4x2 block grid; BC2 endpoints descending so no normalization happens here.
        const uint32_t width = 16, height = 8, columns = 4, rows = 2;
        std::vector<uint8_t> source(size_t(columns) * rows * block_bytes);
        for (size_t at = 0; at < source.size(); ++at) source[at] = uint8_t(at * 7 + 1);
        if (format == TextureFormat::BC2) for (size_t block = 0; block < columns * rows; ++block) {
            auto* color = source.data() + block * 16 + 8;
            color[0] = 0; color[1] = 0xF8; color[2] = 0xE0; color[3] = 7;   // first 0xF800 > second 0x07E0
        }
        std::vector<uint8_t> destination(source.size(), 0xEE);
        reorder_bc(format, source.data(), width, height, destination.data());
        // Every source block lands whole at its Morton block address, and no destination block is left unwritten.
        std::vector<bool> seen(columns * rows, false);
        for (uint32_t row = 0; row < rows; ++row) for (uint32_t column = 0; column < columns; ++column) {
            const uint32_t index = morton_index(column, row, columns, rows);
            REQUIRE(index < columns * rows); CHECK_FALSE(seen[index]); seen[index] = true;
            CHECK(std::memcmp(destination.data() + size_t(index) * block_bytes,
                              source.data() + size_t(row * columns + column) * block_bytes, block_bytes) == 0);
        }
    }
}
TEST_CASE("GXM M17 BC reorder pads a non-power-of-two image and leaves the padding alone") {
    // 9x5 pixels: 3x2 blocks stored in a 4x2 block grid (storage 16x8 pixels), as texture_heap lays it out.
    std::vector<uint8_t> source(6 * 8);
    for (size_t at = 0; at < source.size(); ++at) source[at] = uint8_t(at + 1);
    std::vector<uint8_t> destination(8 * 8, 0xEE);
    reorder_bc(TextureFormat::BC1, source.data(), 9, 5, destination.data());
    const unsigned order[] = {0, 3, 1, 4, 2, 5, 6, 6};   // destination block -> source block (6 = padding)
    for (unsigned block = 0; block < 8; ++block) for (unsigned byte = 0; byte < 8; ++byte)
        CHECK(destination[block * 8 + byte] == (order[block] == 6 ? 0xEE : source[order[block] * 8 + byte]));
}
TEST_CASE("GXM M17 BC reorder takes explicit storage extents for a mip level") {
    // A 4x4 level of a 9x5 chain lives in an 8x8 pixel storage (2x2 blocks): the base's padding halved, not 4x4.
    std::vector<uint8_t> source(8, 0x11);
    std::vector<uint8_t> destination(4 * 8, 0xEE);
    reorder_bc(TextureFormat::BC1, source.data(), 4, 4, 8, 8, destination.data());
    CHECK(destination[0] == 0x11);
    CHECK(destination[8] == 0xEE);
}

TEST_CASE("GXM M17 UBC2 endpoints come out descending, keeping all four colours and the alpha") {
    // The cases of the original copy_block (texture_heap) test: ordinary, and equal endpoints.
    for (bool equal : {false, true}) {
        const uint8_t source[] = {0xAA, 0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE,
            0xE0, 7, uint8_t(equal ? 0xE0 : 0), uint8_t(equal ? 7 : 0xF8), 0xE4, 0xE4, 0xE4, 0xE4};
        uint8_t actual[16]{};
        normalize_ubc2_block(source, actual);
        for (unsigned i = 0; i < 8; ++i) CHECK(actual[i] == source[i]);
        const uint16_t first = uint16_t(actual[8] | (actual[9] << 8)), second = uint16_t(actual[10] | (actual[11] << 8));
        if (equal) CHECK(first == second);
        else CHECK(first > second);
        for (unsigned i = 12; i < 16; ++i) CHECK(actual[i] == (equal ? 0 : 0xB1));
    }
    // Already descending: untouched.
    const uint8_t descending[16] = {1, 2, 3, 4, 5, 6, 7, 8, 0, 0xF8, 0xE0, 7, 0x1B, 0x1B, 0x1B, 0x1B};
    uint8_t same[16]{}; normalize_ubc2_block(descending, same);
    CHECK(std::memcmp(descending, same, 16) == 0);
}

TEST_CASE("GXM M17 linear target stride rounds the width up to eight pixels") {
    CHECK(linear_target_stride(1) == 8);
    CHECK(linear_target_stride(8) == 8);
    CHECK(linear_target_stride(9) == 16);
    CHECK(linear_target_stride(640) == 640);
    CHECK(linear_target_stride(641) == 648);
}

// ---- the arena bytes of a swizzled texture (M17-D7, plan Task 23's census) ----
TEST_CASE("GXM M17 swizzled RGBA8 bytes sum the chain down to one pixel") {
    CHECK(swizzled_texture_bytes({TextureFormat::RGBA8, 8, 4, 1}) == 8 * 4 * 4);
    // 8x4, 4x2, 2x1, 1x1 pixels.
    CHECK(swizzled_texture_bytes({TextureFormat::RGBA8, 8, 4, 4}) == (32 + 8 + 2 + 1) * 4);
    CHECK(swizzled_level_bytes({TextureFormat::RGBA8, 8, 4, 4}, 1) == 8 * 4);
    CHECK(swizzled_level_bytes({TextureFormat::RGBA8, 8, 4, 4}, 3) == 4);
}
TEST_CASE("GXM M17 swizzled block formats bottom out at one 4x4 block per level") {
    // BC1 8x8: 2x2 blocks, then the halved storage 4x4 (one block), then one block for the 2x2 level.
    CHECK(swizzled_level_bytes({TextureFormat::BC1, 8, 8, 3}, 0) == 4 * 8);
    CHECK(swizzled_level_bytes({TextureFormat::BC1, 8, 8, 3}, 1) == 8);
    CHECK(swizzled_level_bytes({TextureFormat::BC1, 8, 8, 3}, 2) == 8);
    CHECK(swizzled_texture_bytes({TextureFormat::BC1, 8, 8, 3}) == 4 * 8 + 8 + 8);
    // BC2 16x4: 4x1 blocks of 16 bytes.
    CHECK(swizzled_texture_bytes({TextureFormat::BC2, 16, 4, 1}) == 4 * 16);
    // A 1x1 BC1 texture is one block.
    CHECK(swizzled_texture_bytes({TextureFormat::BC1, 1, 1, 1}) == 8);
}
TEST_CASE("GXM M17 swizzled bytes pad a non-power-of-two extent and count no target format") {
    CHECK(swizzled_texture_bytes({TextureFormat::RGBA8, 3, 2, 1}) == 4 * 2 * 4);
    CHECK(swizzled_texture_bytes({TextureFormat::RGBA8, 5, 5, 1}) == 8 * 8 * 4);
    CHECK(swizzled_texture_bytes({TextureFormat::D24S8, 64, 64, 1, TextureUsage::DepthTarget}) == 0);
    // Levels past the chain's end have no storage.
    CHECK(swizzled_level_bytes({TextureFormat::RGBA8, 8, 4, 2}, 2) == 0);
}
