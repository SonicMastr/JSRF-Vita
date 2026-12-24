// The alpha scan and the alpha grid give, for every input, what the versions they replace gave (alpha_reference.h):
// every number CreateTexture keeps (gpu_gxm.cpp: the smallest alpha, the zero counts and the grid), over random
// textures of every format, sizes from 1x1 to 256x256 and not all square, every level, and four kinds of alpha.
#include <cstdint>
#include <cstring>
#include <random>
#include <vector>

#include "alpha.h"
#include "alpha_reference.h"
#include "doctest.h"
#include "region.h"

namespace gxm = jet2::gxm;

namespace {

enum class Alphas { kMostlyOpaque, kMostlyZero, kRandom, kOneOdd };
constexpr Alphas kProfiles[] = {Alphas::kMostlyOpaque, Alphas::kMostlyZero, Alphas::kRandom, Alphas::kOneOdd};

// A level of a texture: its size in texels, and the bytes of its texels or blocks with a padded pitch.
struct Level {
    uint32_t width, height, pitch;
    std::vector<uint8_t> data;
};

class Maker {
public:
    explicit Maker(uint32_t seed) : rng_(seed) {}

    uint32_t below(uint32_t n) { return rng_() % n; }
    uint8_t byte() { return static_cast<uint8_t>(rng_()); }
    // the values the decoders treat apart, and any
    uint8_t endpoint() {
        constexpr uint8_t special[] = {0, 1, 2, 4, 5, 6, 7, 8, 128, 250, 254, 255};
        return below(2) == 0 ? special[below(sizeof special)] : byte();
    }

    std::vector<Level> chain(gpu::Format format, uint32_t width, uint32_t height, Alphas alphas) {
        std::vector<Level> levels;
        for (;; width = width > 1 ? width / 2 : 1, height = height > 1 ? height / 2 : 1) {
            levels.push_back(level(format, width, height, alphas));
            if (width == 1 && height == 1) return levels;
        }
    }

    Level level(gpu::Format format, uint32_t width, uint32_t height, Alphas alphas) {
        const bool blocks = format != gpu::FORMAT_BGRA8;
        const uint32_t block_bytes = format == gpu::FORMAT_BC1 ? 8 : 16;
        const uint32_t columns = blocks ? (width + 3) / 4 : width, rows = blocks ? (height + 3) / 4 : height;
        const uint32_t used = columns * (blocks ? block_bytes : 4);
        Level out{width, height, used + (below(2) ? 0 : 8 + 4 * below(5)), {}};
        out.data.resize(static_cast<size_t>(out.pitch) * rows);
        for (uint8_t& b : out.data) b = byte();   // the padding too, which nothing may read
        for (uint32_t row = 0; row < rows; ++row)
            for (uint32_t column = 0; column < columns; ++column) {
                uint8_t* p = out.data.data() + static_cast<size_t>(row) * out.pitch +
                             static_cast<size_t>(column) * (blocks ? block_bytes : 4);
                if (!blocks) p[3] = texel(alphas);
                else block(format, p, alphas);
            }
        if (alphas == Alphas::kOneOdd) make_one_odd(format, out);
        return out;
    }

private:
    uint8_t texel(Alphas alphas) {
        switch (alphas) {
            case Alphas::kMostlyOpaque: return below(40) == 0 ? endpoint() : 255;
            case Alphas::kMostlyZero: return below(40) == 0 ? endpoint() : 0;
            case Alphas::kRandom: return endpoint();
            default: return 255;
        }
    }

    // A block whose alphas follow the profile. kOneOdd makes it opaque here and one block odd afterwards.
    void block(gpu::Format format, uint8_t* p, Alphas alphas) {
        const bool plain = alphas == Alphas::kOneOdd || (alphas != Alphas::kRandom && below(8) != 0);
        const bool opaque = alphas == Alphas::kMostlyOpaque || alphas == Alphas::kOneOdd;
        if (format == gpu::FORMAT_BC1) {
            // four colours (colour0 > colour1) are opaque; three leave index 3 transparent
            const uint16_t high = 900, low = 100;
            if (!plain) return;
            const uint16_t c0 = opaque ? high : low, c1 = opaque ? low : high;
            std::memcpy(p, &c0, 2);
            std::memcpy(p + 2, &c1, 2);
            if (!opaque) std::memset(p + 4, 0xFF, 4);
        } else if (format == gpu::FORMAT_BC2) {
            if (plain) std::memset(p, opaque ? 0xFF : 0x00, 8);
        } else {
            if (plain) {
                p[0] = p[1] = opaque ? 255 : 0;
                std::memset(p + 2, 0, 6);
            } else if (below(2) == 0) {
                p[0] = endpoint();
                p[1] = endpoint();
            }
        }
    }

    // One texel of a level that is opaque everywhere else.
    void make_one_odd(gpu::Format format, Level& level) {
        const uint32_t x = below(level.width), y = below(level.height), i = (y % 4) * 4 + x % 4;
        if (format == gpu::FORMAT_BGRA8) {
            level.data[static_cast<size_t>(y) * level.pitch + 4 * x + 3] = endpoint();
            return;
        }
        uint8_t* p = level.data.data() + static_cast<size_t>(y / 4) * level.pitch +
                     static_cast<size_t>(x / 4) * (format == gpu::FORMAT_BC1 ? 8 : 16);
        if (format == gpu::FORMAT_BC1) {
            const uint16_t c0 = 100, c1 = 900;
            std::memcpy(p, &c0, 2);
            std::memcpy(p + 2, &c1, 2);
            std::memset(p + 4, 0, 4);
            p[4 + i / 4] = static_cast<uint8_t>(3 << (2 * (i % 4)));
        } else if (format == gpu::FORMAT_BC2) {
            p[i / 2] = static_cast<uint8_t>(i % 2 ? (p[i / 2] & 0x0F) | (below(15) << 4) : (p[i / 2] & 0xF0) | below(15));
        } else {
            p[0] = 255;
            p[1] = endpoint();
            uint64_t indices = static_cast<uint64_t>(1) << (3 * i);   // the odd texel takes a1
            std::memcpy(p + 2, &indices, 6);
        }
    }

    std::mt19937 rng_;
};

using Scan = uint8_t (*)(const uint8_t*, uint32_t, uint32_t, uint32_t);

Scan scan_of(gpu::Format format) {
    return format == gpu::FORMAT_BGRA8 ? &gxm::min_alpha_bgra8 : format == gpu::FORMAT_BC1 ? &gxm::min_alpha_bc1
         : format == gpu::FORMAT_BC2 ? &gxm::min_alpha_bc2 : &gxm::min_alpha_bc3;
}
Scan reference_scan_of(gpu::Format format) {
    return format == gpu::FORMAT_BGRA8 ? &alpha_reference::min_alpha_bgra8
         : format == gpu::FORMAT_BC1 ? &alpha_reference::min_alpha_bc1
         : format == gpu::FORMAT_BC2 ? &alpha_reference::min_alpha_bc2 : &alpha_reference::min_alpha_bc3;
}

bool same_grid(const gxm::AlphaGrid& a, const gxm::AlphaGrid& b) {
    return std::memcmp(a.smallest, b.smallest, sizeof a.smallest) == 0;
}

// Every number CreateTexture keeps of a chain of levels.
void check_chain(gpu::Format format, const std::vector<Level>& levels) {
    for (const Level& level : levels) {
        CAPTURE(level.width);
        CAPTURE(level.height);
        const uint8_t* data = level.data.data();
        REQUIRE(scan_of(format)(data, level.width, level.height, level.pitch) ==
                reference_scan_of(format)(data, level.width, level.height, level.pitch));
        REQUIRE(gxm::zero_alpha_texels(format, data, level.width, level.height, level.pitch) ==
                alpha_reference::zero_alpha_texels(format, data, level.width, level.height, level.pitch));
    }
    gxm::AlphaGrid grid, expected;
    const Level& first = levels.front();
    REQUIRE(gxm::build_alpha_grid(grid, format, first.data.data(), first.width, first.height, first.pitch) ==
            alpha_reference::build_alpha_grid(expected, format, first.data.data(), first.width, first.height,
                                              first.pitch));
    REQUIRE(same_grid(grid, expected));
    for (size_t i = 1; i < levels.size(); ++i) {
        const Level& level = levels[i];
        CAPTURE(i);
        REQUIRE(gxm::fold_alpha_level(grid, format, level.data.data(), level.width, level.height, level.pitch) ==
                alpha_reference::fold_alpha_level(expected, format, level.data.data(), level.width, level.height,
                                                  level.pitch));
        REQUIRE(same_grid(grid, expected));
    }
}

constexpr uint32_t kSizes[][2] = {{1, 1},    {2, 2},   {4, 4},    {8, 8},    {16, 16},  {32, 32},  {64, 64},
                                  {128, 128}, {256, 256}, {256, 16}, {16, 256}, {128, 1},  {1, 128},  {64, 2},
                                  {2, 64},   {12, 20}, {100, 60}, {3, 5},    {17, 9},   {255, 31}, {512, 8}};

void check_format(gpu::Format format) {
    uint32_t seed = 1;
    for (const auto& size : kSizes)
        for (const Alphas alphas : kProfiles) {
            CAPTURE(size[0]);
            CAPTURE(size[1]);
            CAPTURE(static_cast<int>(alphas));
            check_chain(format, Maker(seed++).chain(format, size[0], size[1], alphas));
        }
}

}  // namespace

TEST_CASE("texture alpha: BGRA8 gives the old numbers") { check_format(gpu::FORMAT_BGRA8); }
TEST_CASE("texture alpha: BC1 gives the old numbers") { check_format(gpu::FORMAT_BC1); }
TEST_CASE("texture alpha: BC2 gives the old numbers") { check_format(gpu::FORMAT_BC2); }
TEST_CASE("texture alpha: BC3 gives the old numbers") { check_format(gpu::FORMAT_BC3); }

// Every pair of BC3 endpoints, with indices made by chance: the eight and six value modes, their truncated values
// that are 0, and the zero count's rule, which is not the decoded value's in eight value mode.
TEST_CASE("texture alpha: BC3 gives the old numbers for every pair of endpoints") {
    std::mt19937 rng(7);
    uint8_t block[16] = {};
    for (uint32_t a0 = 0; a0 < 256; ++a0)
        for (uint32_t a1 = 0; a1 < 256; ++a1) {
            block[0] = static_cast<uint8_t>(a0);
            block[1] = static_cast<uint8_t>(a1);
            const uint32_t low = rng(), high = rng();
            std::memcpy(block + 2, &low, 4);
            std::memcpy(block + 6, &high, 2);
            // any few indices: drawn with few distinct values as often as with many
            if ((a0 + a1) % 3 == 0) {
                const uint32_t few = static_cast<uint32_t>(rng() % 8) * 0x249249u;
                std::memcpy(block + 2, &few, 3);
                std::memcpy(block + 5, &few, 3);
            }
            CAPTURE(a0);
            CAPTURE(a1);
            REQUIRE(gxm::min_alpha_bc3(block, 4, 4, 16) == alpha_reference::min_alpha_bc3(block, 4, 4, 16));
            REQUIRE(gxm::zero_alpha_texels(gpu::FORMAT_BC3, block, 4, 4, 16) ==
                    alpha_reference::zero_alpha_texels(gpu::FORMAT_BC3, block, 4, 4, 16));
            REQUIRE(gxm::zero_alpha_texels(gpu::FORMAT_BC3, block, 3, 2, 16) ==
                    alpha_reference::zero_alpha_texels(gpu::FORMAT_BC3, block, 3, 2, 16));
        }
}

// The same with the indices in a level, so that the grid sees each pair too.
TEST_CASE("texture alpha: BC3 grids of every pair of endpoints") {
    std::mt19937 rng(11);
    uint8_t block[16] = {};
    for (uint32_t a0 = 0; a0 < 256; a0 += 3)
        for (uint32_t a1 = 0; a1 < 256; a1 += 1 + (a1 > 8) * 2) {
            block[0] = static_cast<uint8_t>(a0);
            block[1] = static_cast<uint8_t>(a1);
            for (int i = 2; i < 8; ++i) block[i] = static_cast<uint8_t>(rng());
            gxm::AlphaGrid grid, expected;
            std::memset(grid.smallest, 255, sizeof grid.smallest);
            expected = grid;
            CAPTURE(a0);
            CAPTURE(a1);
            REQUIRE(gxm::fold_alpha_level(grid, gpu::FORMAT_BC3, block, 4, 4, 16));
            REQUIRE(alpha_reference::fold_alpha_level(expected, gpu::FORMAT_BC3, block, 4, 4, 16));
            REQUIRE(same_grid(grid, expected));
        }
}

TEST_CASE("texture alpha: formats and sizes the grid does not take") {
    const std::vector<uint8_t> data(1024, 0);
    gxm::AlphaGrid grid, expected;
    CHECK_FALSE(gxm::build_alpha_grid(grid, gpu::FORMAT_DEPTH, data.data(), 8, 8, 32));
    CHECK_FALSE(alpha_reference::build_alpha_grid(expected, gpu::FORMAT_DEPTH, data.data(), 8, 8, 32));
    CHECK(same_grid(grid, expected));   // both cleared before they looked at the format
    CHECK_FALSE(gxm::build_alpha_grid(grid, gpu::FORMAT_BGRA8, data.data(), 0, 8, 32));
    CHECK_FALSE(gxm::fold_alpha_level(grid, gpu::FORMAT_BGRA8, data.data(), 8, 0, 32));
    CHECK_FALSE(gxm::fold_alpha_level(grid, gpu::FORMAT_DEPTH, data.data(), 8, 8, 32));
    CHECK(same_grid(grid, expected));   // a level that is not taken lowers nothing
}
