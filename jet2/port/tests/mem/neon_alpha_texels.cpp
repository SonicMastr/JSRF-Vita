// The NEON loops of alpha_rows.h give the same answers as the plain ones. On the PC this builds
// against tests/mem/neon_shim, a plain C++ model of the intrinsics used: it checks the index arithmetic, not the real
// intrinsics. On the device only the NEON form runs.
#include <doctest.h>

#include <cstring>
#include <random>
#include <vector>

#include "alpha_rows.h"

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
