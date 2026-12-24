// Source rows -> the Vita's swizzled, linear and block-compressed storage, on tiny hand-made patterns. A pixel's bytes
// spell its index, so the expected order is readable.
#include <doctest.h>

#include <cstring>
#include <string>
#include <vector>

#include "textures_convert.h"

using namespace jet2gxm;

namespace {
TexturePlan plan_of(uint32_t width, uint32_t height, uint32_t levels, gpu::Format format = gpu::FORMAT_BGRA8,
                    gpu::Kind kind = gpu::KIND_2D, bool mips = false) {
    gpu::TextureDesc d;
    d.width = width;
    d.height = height;
    d.levels = levels;
    d.format = format;
    d.kind = kind;
    d.generateMips = mips;
    TexturePlan plan;
    std::string err;
    REQUIRE_MESSAGE(plan_texture(d, plan, err), err);
    return plan;
}

// width x height pixels whose value is y*width+x.
std::vector<uint32_t> numbered(uint32_t width, uint32_t height, uint32_t base = 0) {
    std::vector<uint32_t> pixels(width * height);
    for (uint32_t i = 0; i < pixels.size(); ++i) pixels[i] = base + i;
    return pixels;
}

std::vector<uint32_t> words(const std::vector<uint8_t>& bytes, size_t first, size_t count) {
    std::vector<uint32_t> out(count);
    std::memcpy(out.data(), bytes.data() + first * 4, count * 4);
    return out;
}

std::vector<uint8_t> converted(const TexturePlan& plan, uint32_t level, const void* src, uint32_t pitch) {
    std::vector<uint8_t> out(plan.level[level].bytes, 0xEE);
    convert_level(plan, level, src, pitch, out.data());
    return out;
}
}  // namespace

TEST_CASE("Morton order takes y's bit first and packs the rest of a rectangle") {
    CHECK(morton_index(0, 0, 4, 4) == 0);
    CHECK(morton_index(0, 1, 4, 4) == 1);
    CHECK(morton_index(1, 0, 4, 4) == 2);
    CHECK(morton_index(1, 1, 4, 4) == 3);
    CHECK(morton_index(0, 2, 4, 4) == 4);
    CHECK(morton_index(2, 0, 4, 4) == 8);
    CHECK(morton_index(3, 3, 4, 4) == 15);
    CHECK(morton_index(2, 0, 8, 2) == 4);   // x1 follows x0 once y has no more bits
    CHECK(morton_index(7, 1, 8, 2) == 15);
}

TEST_CASE("a 2x2 texture is stored column first") {
    const TexturePlan plan = plan_of(2, 2, 1);
    const uint32_t src[4] = {10, 11, 12, 13};
    CHECK(words(converted(plan, 0, src, 8), 0, 4) == std::vector<uint32_t>{10, 12, 11, 13});
}

TEST_CASE("a 4x4 texture is Morton ordered") {
    const TexturePlan plan = plan_of(4, 4, 1);
    const std::vector<uint32_t> src = numbered(4, 4);
    CHECK(words(converted(plan, 0, src.data(), 16), 0, 16) ==
          std::vector<uint32_t>{0, 4, 1, 5, 8, 12, 9, 13, 2, 6, 3, 7, 10, 14, 11, 15});
}

TEST_CASE("a wide 8x4 texture is two tiles side by side") {
    const TexturePlan plan = plan_of(8, 4, 1);
    const std::vector<uint32_t> src = numbered(8, 4);
    const std::vector<uint32_t> out = words(converted(plan, 0, src.data(), 32), 0, 32);
    CHECK(std::vector<uint32_t>(out.begin(), out.begin() + 4) == std::vector<uint32_t>{0, 8, 1, 9});
    CHECK(std::vector<uint32_t>(out.begin() + 16, out.begin() + 20) == std::vector<uint32_t>{4, 12, 5, 13});
}

TEST_CASE("every size's swizzle matches the Morton index of each texel, with a padded source pitch") {
    const uint32_t sizes[][2] = {{1, 1}, {1, 16}, {16, 1}, {2, 8}, {4, 4}, {16, 16}, {64, 8}, {8, 64}, {32, 128}};
    for (const auto& size : sizes) {
        const uint32_t width = size[0], height = size[1], pitch = width * 4 + 12;
        const TexturePlan plan = plan_of(width, height, 1);
        std::vector<uint8_t> src(size_t(pitch) * height, 0x5A);
        for (uint32_t y = 0; y < height; ++y)
            for (uint32_t x = 0; x < width; ++x) {
                const uint32_t value = y << 16 | x;
                std::memcpy(&src[size_t(y) * pitch + x * 4], &value, 4);
            }
        const std::vector<uint8_t> out = converted(plan, 0, src.data(), pitch);
        for (uint32_t y = 0; y < height; ++y)
            for (uint32_t x = 0; x < width; ++x) {
                uint32_t value = 0;
                std::memcpy(&value, &out[size_t(morton_index(x, y, width, height)) * 4], 4);
                REQUIRE_MESSAGE(value == (y << 16 | x), "size ", width, "x", height, " at ", x, ",", y);
            }
    }
}

TEST_CASE("a linear texture copies its rows and zeroes the stride padding") {
    const TexturePlan plan = plan_of(3, 2, 1);
    REQUIRE(plan.shape == TextureShape::Linear);
    const uint32_t src[8] = {1, 2, 3, 99, 4, 5, 6, 99};   // pitch of 4 pixels
    const std::vector<uint32_t> out = words(converted(plan, 0, src, 16), 0, 16);
    CHECK(out == std::vector<uint32_t>{1, 2, 3, 0, 0, 0, 0, 0, 4, 5, 6, 0, 0, 0, 0, 0});
}

TEST_CASE("BC1 blocks are reordered on the block grid and their bytes kept") {
    const TexturePlan plan = plan_of(8, 8, 1, gpu::FORMAT_BC1);
    std::vector<uint8_t> src(32);
    for (size_t i = 0; i < src.size(); ++i) src[i] = uint8_t(i);
    const std::vector<uint8_t> out = converted(plan, 0, src.data(), 16);
    // Block grid 2x2: storage order is source blocks 0, 2, 1, 3.
    const int order[4] = {0, 2, 1, 3};
    for (int i = 0; i < 4; ++i) CHECK(std::memcmp(&out[i * 8], &src[order[i] * 8], 8) == 0);
}

namespace {
// One BC2 block: alpha bytes, then colour endpoints c0, c1 and 4 bytes of selectors.
std::vector<uint8_t> bc2_block(uint16_t c0, uint16_t c1, uint8_t selectors) {
    std::vector<uint8_t> block(16);
    for (int i = 0; i < 8; ++i) block[i] = uint8_t(0xA0 + i);
    block[8] = uint8_t(c0);
    block[9] = uint8_t(c0 >> 8);
    block[10] = uint8_t(c1);
    block[11] = uint8_t(c1 >> 8);
    for (int i = 12; i < 16; ++i) block[i] = selectors;
    return block;
}
}  // namespace

TEST_CASE("BC2 and BC3 colour halves are made four-colour for the UBC formats") {
    // UBC colour blocks with c0 <= c1 decode as the three-colour (punch-through) palette on the SGX; BC2/BC3 never
    // do, so the endpoints are swapped and the selectors flipped (copied from our M16 finding).
    for (const gpu::Format format : {gpu::FORMAT_BC2, gpu::FORMAT_BC3}) {
        const TexturePlan plan = plan_of(4, 4, 1, format);

        std::vector<uint8_t> ascending = bc2_block(0x0001, 0x0002, 0x1B);
        std::vector<uint8_t> out = converted(plan, 0, ascending.data(), 16);
        CHECK(std::memcmp(out.data(), ascending.data(), 8) == 0);
        CHECK(std::vector<uint8_t>(out.begin() + 8, out.end()) ==
              std::vector<uint8_t>{0x02, 0x00, 0x01, 0x00, 0x4E, 0x4E, 0x4E, 0x4E});

        std::vector<uint8_t> descending = bc2_block(0x0002, 0x0001, 0x1B);
        out = converted(plan, 0, descending.data(), 16);
        CHECK(out == descending);

        std::vector<uint8_t> equal = bc2_block(0x0003, 0x0003, 0xFF);
        out = converted(plan, 0, equal.data(), 16);
        CHECK(std::vector<uint8_t>(out.begin() + 12, out.end()) == std::vector<uint8_t>{0, 0, 0, 0});
    }
}

TEST_CASE("every size's blocks are stored at the Morton index of the block, with a padded source pitch") {
    // Against the definition, block by block: the conversion copies two rows of blocks at once where it can.
    const uint32_t sizes[][2] = {{4, 4}, {4, 64}, {64, 4}, {8, 32}, {32, 8}, {16, 16}, {64, 32}, {32, 128}, {128, 128}};
    for (const gpu::Format format : {gpu::FORMAT_BC1, gpu::FORMAT_BC2, gpu::FORMAT_BC3}) {
        const uint32_t block = format == gpu::FORMAT_BC1 ? 8 : 16;
        for (const auto& size : sizes) {
            const uint32_t columns = size[0] / 4, rows = size[1] / 4, pitch = columns * block + 24;
            const TexturePlan plan = plan_of(size[0], size[1], 1, format);
            std::vector<uint8_t> src(size_t(pitch) * rows, 0x5A);
            for (uint32_t y = 0; y < rows; ++y)
                for (uint32_t x = 0; x < columns; ++x) {
                    uint8_t* at = &src[size_t(y) * pitch + x * block];
                    for (uint32_t i = 0; i < block; ++i) at[i] = uint8_t(x * 7 + y * 13 + i);
                    // the colour half's first endpoint is the larger, so that BC2 and BC3 keep its bytes too
                    at[block - 8] = uint8_t(x), at[block - 7] = 0xF0, at[block - 6] = uint8_t(y), at[block - 5] = 0x10;
                }
            const std::vector<uint8_t> out = converted(plan, 0, src.data(), pitch);
            for (uint32_t y = 0; y < rows; ++y)
                for (uint32_t x = 0; x < columns; ++x)
                    REQUIRE_MESSAGE(std::memcmp(&out[size_t(morton_index(x, y, columns, rows)) * block],
                                                &src[size_t(y) * pitch + x * block], block) == 0,
                                    "format ", int(format), " size ", size[0], "x", size[1], " block ", x, ",", y);
        }
    }
}

TEST_CASE("a region of blocks lands where the whole level puts it, at any block") {
    for (const gpu::Format format : {gpu::FORMAT_BC1, gpu::FORMAT_BC3}) {
        const uint32_t block = format == gpu::FORMAT_BC1 ? 8 : 16, pitch = 8 * block;
        const TexturePlan plan = plan_of(32, 16, 1, format);
        std::vector<uint8_t> src(size_t(pitch) * 4);
        for (size_t i = 0; i < src.size(); ++i) src[i] = uint8_t(i * 31 + i / 256);
        const std::vector<uint8_t> whole = converted(plan, 0, src.data(), pitch);
        for (uint32_t y = 0; y < 4; ++y)
            for (uint32_t x = 0; x < 8; ++x)
                for (uint32_t rows = 1; y + rows <= 4; ++rows)
                    for (uint32_t columns = 1; x + columns <= 8; ++columns) {
                        std::vector<uint8_t> level(plan.level[0].bytes, 0xEE);
                        std::string err;
                        REQUIRE(convert_region(plan, 0, {x * 4, y * 4, columns * 4, rows * 4},
                                               &src[size_t(y) * pitch + x * block], pitch, level.data(), err));
                        for (uint32_t by = 0; by < 4; ++by)
                            for (uint32_t bx = 0; bx < 8; ++bx) {
                                const size_t at = size_t(morton_index(bx, by, 8, 4)) * block;
                                const bool inside = bx >= x && bx < x + columns && by >= y && by < y + rows;
                                if (inside) REQUIRE(std::memcmp(&level[at], &whole[at], block) == 0);
                                if (!inside) REQUIRE(level[at] == 0xEE);
                            }
                    }
    }
}

TEST_CASE("mips are box filtered with rounding and swizzled") {
    const TexturePlan plan = plan_of(4, 4, 1, gpu::FORMAT_BGRA8, gpu::KIND_2D, true);
    REQUIRE(plan.levels == 3);
    // Channel 0 of each pixel is y*4+x, the others 0.
    const std::vector<uint32_t> src = numbered(4, 4);
    gpu::SubData data{src.data(), 16, 0};
    std::vector<uint8_t> out(plan.bytes, 0);
    ConvertScratch scratch;
    std::string err;
    REQUIRE(convert_image(plan, &data, out.data(), scratch, err));
    // Level 1: blocks {0,1,4,5} {2,3,6,7} {8,9,12,13} {10,11,14,15} average to 2.5->3, 4.5->5, 10.5->11, 12.5->13;
    // stored column first: 3, 11, 5, 13.
    CHECK(words(out, plan.level[1].offset / 4, 4) == std::vector<uint32_t>{3, 11, 5, 13});
    CHECK(words(out, plan.level[2].offset / 4, 1) == std::vector<uint32_t>{8});   // (3+5+11+13+2)/4
}

TEST_CASE("the mips of a 1xN texture average pairs") {
    const TexturePlan plan = plan_of(4, 1, 1, gpu::FORMAT_BGRA8, gpu::KIND_2D, true);
    REQUIRE(plan.levels == 3);
    const uint32_t src[4] = {10, 13, 20, 23};
    gpu::SubData data{src, 16, 0};
    std::vector<uint8_t> out(plan.bytes, 0);
    ConvertScratch scratch;
    std::string err;
    REQUIRE(convert_image(plan, &data, out.data(), scratch, err));
    CHECK(words(out, plan.level[1].offset / 4, 2) == std::vector<uint32_t>{12, 22});   // (10+13+1)/2, (20+23+1)/2
    CHECK(words(out, plan.level[2].offset / 4, 1) == std::vector<uint32_t>{17});
}

TEST_CASE("a cube writes each face's level 0 one after the other") {
    const TexturePlan plan = plan_of(2, 2, 2, gpu::FORMAT_BGRA8, gpu::KIND_CUBE);
    REQUIRE(plan.supplied_levels == 2);
    std::vector<std::vector<uint32_t>> faces;
    std::vector<gpu::SubData> data;
    for (uint32_t face = 0; face < 6; ++face) faces.push_back(numbered(2, 2, face * 100));
    for (uint32_t face = 0; face < 6; ++face) {
        data.push_back({faces[face].data(), 8, 0});
        data.push_back({nullptr, 0, 0});   // the level the plan drops
    }
    std::vector<uint8_t> out(plan.bytes, 0);
    ConvertScratch scratch;
    std::string err;
    REQUIRE(convert_image(plan, data.data(), out.data(), scratch, err));
    for (uint32_t face = 0; face < 6; ++face)
        CHECK(words(out, face * plan.face_bytes / 4, 4) ==
              std::vector<uint32_t>{face * 100, face * 100 + 2, face * 100 + 1, face * 100 + 3});
}

TEST_CASE("an image with no data is zeroed, and a missing level is refused") {
    const TexturePlan plan = plan_of(4, 4, 3);
    std::vector<uint8_t> out(plan.bytes, 0xAB);
    ConvertScratch scratch;
    std::string err;
    REQUIRE(convert_image(plan, nullptr, out.data(), scratch, err));
    CHECK(out == std::vector<uint8_t>(plan.bytes, 0));

    const std::vector<uint32_t> top = numbered(4, 4);
    gpu::SubData data[3] = {{top.data(), 16, 0}, {nullptr, 0, 0}, {top.data(), 4, 0}};
    CHECK_FALSE(convert_image(plan, data, out.data(), scratch, err));
    CHECK(err.find("level 1") != std::string::npos);
}

TEST_CASE("a region is written into a swizzled level") {
    const TexturePlan plan = plan_of(4, 4, 1);
    const std::vector<uint32_t> src = numbered(4, 4);
    std::vector<uint8_t> level = converted(plan, 0, src.data(), 16);
    const uint32_t patch[4] = {100, 101, 102, 103};
    std::string err;
    REQUIRE(convert_region(plan, 0, {2, 1, 2, 2}, patch, 8, level.data(), err));
    std::vector<uint32_t> expected = {0, 4, 1, 5, 8, 12, 9, 13, 2, 6, 3, 7, 10, 14, 11, 15};
    expected[morton_index(2, 1, 4, 4)] = 100;
    expected[morton_index(3, 1, 4, 4)] = 101;
    expected[morton_index(2, 2, 4, 4)] = 102;
    expected[morton_index(3, 2, 4, 4)] = 103;
    CHECK(words(level, 0, 16) == expected);
}

TEST_CASE("a region of a compressed level must be whole blocks and inside the level") {
    const TexturePlan plan = plan_of(8, 8, 1, gpu::FORMAT_BC1);
    std::vector<uint8_t> level(plan.level[0].bytes, 0);
    const std::vector<uint8_t> block = {1, 2, 3, 4, 5, 6, 7, 8};
    std::string err;
    CHECK_FALSE(convert_region(plan, 0, {2, 0, 4, 4}, block.data(), 8, level.data(), err));
    CHECK_FALSE(convert_region(plan, 0, {8, 0, 4, 4}, block.data(), 8, level.data(), err));
    REQUIRE(convert_region(plan, 0, {4, 4, 4, 4}, block.data(), 8, level.data(), err));
    CHECK(std::memcmp(&level[24], block.data(), 8) == 0);   // block (1,1) of a 2x2 grid
}
