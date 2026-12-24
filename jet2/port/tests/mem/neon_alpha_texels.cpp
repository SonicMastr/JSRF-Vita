// The NEON loops of alpha_rows.h and xbox_texels.h give the same answers as the plain ones. On the PC this builds
// against tests/mem/neon_shim, a plain C++ model of the intrinsics used: it checks the index arithmetic, not the real
// intrinsics. On the device only the NEON form runs.
#include <doctest.h>

#include <cstring>
#include <random>
#include <vector>

#include "alpha_rows.h"
#include "xbox_texels.h"

namespace {

std::vector<uint8_t> noise(size_t bytes, uint32_t seed) {
    std::mt19937 rng(seed);
    std::vector<uint8_t> out(bytes);
    for (uint8_t& byte : out) byte = static_cast<uint8_t>(rng() % 4 == 0 ? rng() % 3 : rng());
    return out;
}

}  // namespace

TEST_CASE("NEON alpha row loops equal the plain ones, for every tail length") {
    namespace rows = jet2::gxm;
    for (uint32_t width = 1; width <= 100; ++width) {
        CAPTURE(width);
        const std::vector<uint8_t> row = noise(width * 4, width), values = noise(width, width + 500);
        std::vector<uint8_t> a = noise(width, width + 1000), b = a;
        rows::portable::lower_column(values.data(), width, a.data());
        rows::neon::lower_column(values.data(), width, b.data());
        CHECK(a == b);
        rows::portable::lower_column_bgra8(row.data(), width, a.data());
        rows::neon::lower_column_bgra8(row.data(), width, b.data());
        CHECK(a == b);
        CHECK(rows::portable::smallest_alpha_bgra8(row.data(), width) ==
              rows::neon::smallest_alpha_bgra8(row.data(), width));
        CHECK(rows::portable::zero_alphas_bgra8(row.data(), width) == rows::neon::zero_alphas_bgra8(row.data(), width));
    }
}

TEST_CASE("NEON alpha zero count does not wrap a lane") {
    // more than 255 rounds of 16 zero texels
    const std::vector<uint8_t> row(4 * 16 * 600, 0);
    CHECK(jet2::gxm::neon::zero_alphas_bgra8(row.data(), 16 * 600) == 16 * 600);
}

TEST_CASE("NEON search for a transparent BC1 texel equals the plain one, wherever the texel is") {
    namespace rows = jet2::gxm;
    // opaque blocks: index 3 with four colours (colour0 100, colour1 99), and three colours (99, 100) without index 3
    const uint8_t four[8] = {100, 0, 99, 0, 0xFF, 0xFF, 0xFF, 0xFF}, three[8] = {99, 0, 100, 0, 0x55, 0xAA, 0x00, 0x99};
    for (uint32_t count = 1; count <= 40; ++count) {
        CAPTURE(count);
        std::vector<uint8_t> blocks;
        for (uint32_t i = 0; i < count; ++i) {
            const uint8_t* const block = i % 3 ? four : three;
            blocks.insert(blocks.end(), block, block + 8);
        }
        CHECK_FALSE(rows::portable::transparent_in_bc1(blocks.data(), count));
        CHECK_FALSE(rows::neon::transparent_in_bc1(blocks.data(), count));
        for (uint32_t texel = 0; texel < 16 * count; ++texel) {
            CAPTURE(texel);
            std::vector<uint8_t> odd = blocks;
            uint8_t* const block = odd.data() + 8 * (texel / 16);
            const uint8_t equal[8] = {7, 1, 7, 1, 0, 0, 0, 0};   // equal colours are the mode of three
            std::memcpy(block, equal, sizeof equal);
            block[4 + texel % 16 / 4] = static_cast<uint8_t>(3 << (2 * (texel % 4)));
            CHECK(rows::portable::transparent_in_bc1(odd.data(), count));
            CHECK(rows::neon::transparent_in_bc1(odd.data(), count));
        }
    }
    // the colours compare as unsigned numbers
    const uint8_t high[64] = {0, 0x80, 0xFF, 0x7F, 0xFF, 0xFF, 0xFF, 0xFF};
    CHECK_FALSE(rows::neon::transparent_in_bc1(high, 1));
    std::vector<uint8_t> eight;
    for (int i = 0; i < 8; ++i) eight.insert(eight.end(), high, high + 8);
    CHECK_FALSE(rows::neon::transparent_in_bc1(eight.data(), 8));
}

TEST_CASE("NEON tile conversion equals the plain one") {
    const uint32_t sizes[][2] = {{4, 4}, {8, 8}, {64, 4}, {4, 64}, {128, 32}, {32, 128}, {256, 256}};
    for (uint32_t format = 0x02; format <= 0x07; ++format)
        for (const auto& size : sizes) {
            CAPTURE(format);
            CAPTURE(size[0]);
            CAPTURE(size[1]);
            const std::vector<uint8_t> src = noise(size_t(size[0]) * size[1] * (format >= 0x06 ? 4 : 2), format);
            std::vector<uint32_t> a(size_t(size[0]) * size[1], 1), b(a.size(), 2);
            jet2gxm::portable::convert_xbox_tiles(format, src.data(), size[0], size[1], a.data());
            jet2gxm::neon::convert_xbox_tiles(format, src.data(), size[0], size[1], b.data());
            CHECK(a == b);
        }
}
