// The NEON kernels give the same bytes as the portable ones. On the PC this builds against tests/mem/neon_shim, a
// plain C++ model of the few intrinsics used: it checks the index arithmetic, not the real intrinsics.
#include <doctest.h>

#include <cstring>
#include <vector>

#include "textures_convert.h"

using namespace jet2gxm;

namespace {
std::vector<uint8_t> noise(size_t bytes) {
    std::vector<uint8_t> out(bytes);
    uint32_t state = 0x12345678;
    for (uint8_t& byte : out) {
        state = state * 1664525u + 1013904223u;
        byte = uint8_t(state >> 24);
    }
    return out;
}
}  // namespace

TEST_CASE("NEON tile swizzle equals the portable one") {
    const uint32_t sizes[][2] = {{4, 4}, {8, 8}, {64, 4}, {4, 64}, {128, 32}, {256, 256}};
    for (const auto& size : sizes) {
        const uint32_t width = size[0], height = size[1], pitch = width * 4 + 8;
        const std::vector<uint8_t> src = noise(size_t(pitch) * height);
        std::vector<uint8_t> a(size_t(width) * height * 4, 1), b(a.size(), 2);
        portable::swizzle_bgra8_tiles(src.data(), pitch, width, height, a.data());
        neon::swizzle_bgra8_tiles(src.data(), pitch, width, height, b.data());
        CHECK(a == b);
    }
}

TEST_CASE("NEON box filter equals the portable one, for every tail length") {
    const std::vector<uint8_t> row0 = noise(512), row1 = noise(512);
    for (uint32_t width = 1; width <= 40; ++width) {
        std::vector<uint8_t> a(width * 4, 1), b(width * 4, 2);
        portable::halve_rows(row0.data(), row1.data() + 4, width, a.data());
        neon::halve_rows(row0.data(), row1.data() + 4, width, b.data());
        CHECK(a == b);
    }
}

TEST_CASE("the box filter rounds to the nearest value") {
    const uint8_t top[8] = {255, 0, 1, 2, 255, 0, 2, 3};
    const uint8_t bottom[8] = {255, 0, 3, 4, 255, 0, 3, 4};
    uint8_t out[4];
    neon::halve_rows(top, bottom, 1, out);
    CHECK(out[0] == 255);
    CHECK(out[1] == 0);
    CHECK(out[2] == 2);   // (1+2+3+3+2)/4
    CHECK(out[3] == 3);   // (2+3+4+4+2)/4
}
