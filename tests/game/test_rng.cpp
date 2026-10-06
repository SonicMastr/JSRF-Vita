// The game's random number generator, decompiled (spec M7 §1 criterion 2), on a test copy of the image's globals.
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>
#include <vector>

#include "game/guest.h"
#include "rng.h"

namespace {

// The XBE image's span (0x00010000 to 0x00288620, spec §4) as a zeroed buffer the game code reads its globals from.
struct ImageFixture {
    std::vector<uint8_t> image = std::vector<uint8_t>(0x00288620 - 0x00010000, 0);
    ImageFixture() {
        game::set_image(image.data());
        // The scale rng_next_unit multiplies by: the float at 0x001E0E9C, bytes 80 00 80 37 in the XBE
        // (0x37800080 = 2^-16 * (1 + 2^-16)).
        const uint8_t scale[4] = {0x80, 0x00, 0x80, 0x37};
        std::memcpy(&image[0x001E0E9C - 0x00010000], scale, 4);
    }
    ~ImageFixture() { game::set_image(nullptr); }
    uint32_t dword(uint32_t address) const {
        uint32_t v;
        std::memcpy(&v, &image[address - 0x00010000], 4);
        return v;
    }
};

}  // namespace

TEST_CASE("rng_seed stores the seed; rng_next15 steps state * 0x55 + 0x7F and returns its low 15 bits") {
    ImageFixture f;
    game::rng_seed(0x12345678);
    CHECK(f.dword(0x0022E58C) == 0x12345678u);
    // 0x12345678 * 0x55 + 0x7F = 0x0B60B657 (mod 2^32), whose low 15 bits are 13911.
    CHECK(game::rng_next15() == 13911u);
    CHECK(f.dword(0x0022E58C) == 0x0B60B657u);
    // 0x0B60B657 * 0x55 + 0x7F = 0xC71C8B62: 2914.
    CHECK(game::rng_next15() == 2914u);
}

TEST_CASE("rng_next_unit steps the same state, keeps its low 16 bits at 0x00264BB4 and scales them") {
    ImageFixture f;
    game::rng_seed(0x12345678);
    // The state becomes 0x0B60B657; its low 16 bits are 0xB657 = 46679, times 2^-16 * (1 + 2^-16).
    const float value = game::rng_next_unit();
    CHECK(f.dword(0x00264BB4) == 46679u);
    CHECK(value == doctest::Approx(0.712275883f).epsilon(1e-7));
    CHECK(f.dword(0x0022E58C) == 0x0B60B657u);
}
