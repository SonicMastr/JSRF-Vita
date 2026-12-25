// The colours packed in NEON (game/colour_pack.h, over the shim) beside the game's sums: rint(x * 255.0f) of each number,
// shifted and combined as CColourPacker does it.
#include <math.h>

#include <limits>
#include <random>

#include "../../game/colour_pack.h"
#include "doctest.h"

// The game's rint (0x0014C690, CVTSS2SI): to nearest, halves to even; 80000000h past an int and for a NaN.
static uint32_t game_rint(float x) {
    if (!(x >= -2147483648.0f && x < 2147483648.0f)) return 0x80000000u;
    return static_cast<uint32_t>(lrintf(x));
}

static uint32_t game_colour(const float * v) {
    const uint32_t x = game_rint(v[0] * 255.0f), y = game_rint(v[1] * 255.0f), z = game_rint(v[2] * 255.0f);
    const uint32_t w = game_rint(v[3] * 255.0f);
    return ((((w << 8) | x) << 8 | y) << 8) | z;
}

static uint32_t game_colour3(const float * v) {
    const uint32_t x = game_rint(v[0] * 255.0f), y = game_rint(v[1] * 255.0f), z = game_rint(v[2] * 255.0f);
    return z | (x << 8 | y) << 8;
}

static void check_equal(const float * v) {
    CAPTURE(v[0]);
    CAPTURE(v[1]);
    CAPTURE(v[2]);
    CAPTURE(v[3]);
    uint32_t packed = 0;
    REQUIRE(jet2_pack_colour(v, &packed));
    CHECK(packed == game_colour(v));
    REQUIRE(jet2_pack_colour3(v, &packed));
    CHECK(packed == game_colour3(v));
}

TEST_CASE("colour pack: colours, halves and numbers outside 0 to 1 pack as the game packs them") {
    for (int n = -600; n <= 1200; n++) {   // every whole and half step of a byte, each in every place
        const float step = static_cast<float>(n) * 0.5f / 255.0f;
        const float v[4][4] = {{step, 0.2f, 0.4f, 1.0f}, {1.0f, step, 0.3f, 0.0f}, {0.1f, 0.9f, step, 0.5f},
                               {0.6f, 0.7f, 0.8f, step}};
        for (const auto & colour : v) check_equal(colour);
    }
    const float half[4] = {0.5f, 0.5f, 0.5f, 0.5f};   // 127.5 goes to the even 128
    uint32_t packed = 0;
    REQUIRE(jet2_pack_colour(half, &packed));
    CHECK(packed == 0x80808080u);
    std::mt19937 random(75);
    for (int trial = 0; trial < 20000; trial++) {
        std::uniform_real_distribution<float> size(-8000.0f, 8000.0f), unit(0.0f, 1.0f);
        float v[4];
        for (float & x : v) x = random() % 4 == 0 ? size(random) : unit(random);
        check_equal(v);
    }
}

TEST_CASE("colour pack: a number too large for the sum, or none at all, is left to the game's code") {
    const float inf = std::numeric_limits<float>::infinity(), nan = std::numeric_limits<float>::quiet_NaN();
    for (const float bad : {9000.0f, -9000.0f, 1e9f, -1e20f, inf, -inf, nan}) {
        for (int place = 0; place < 4; place++) {
            float v[4] = {0.1f, 0.2f, 0.3f, 0.4f};
            v[place] = bad;
            CAPTURE(bad);
            CAPTURE(place);
            uint32_t packed = 0x12345678u;
            CHECK_FALSE(jet2_pack_colour(v, &packed));
            CHECK(packed == 0x12345678u);
            CHECK(jet2_pack_colour3(v, &packed) == (place == 3));   // w is not one of its three
        }
    }
}
