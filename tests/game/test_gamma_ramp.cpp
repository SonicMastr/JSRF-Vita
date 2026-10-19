// The gamma ramp's builder (0x00151DD0), on guest memory: the object's three tables, and the result dword 0x00264BB4
// that clamp_float (0x0014CCA0) stores. The expected bytes are worked from the disassembly with the x87's 53-bit
// arithmetic (each value stored as a float only where the original stores a dword).
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>
#include <limits>

#include "draw/draw.h"
#include "guest_memory.h"
#include "math/math.h"

namespace dr = game::draw;

namespace {

struct GammaFixture : test_support::GuestMemory {
    static constexpr xmem::GuestAddr kObject = 0x00265000;
    GammaFixture() : GuestMemory(0x00264000, 0x00266000) {
        std::memset(&at<uint8_t>(kObject), 0xAA, sizeof(dr::GammaControl));
        at<uint32_t>(game::math::kResult) = 0xCCCCCCCCu;
    }
    dr::GammaControl* object() { return &at<dr::GammaControl>(kObject); }
    uint32_t build(float contrast, float brightness, uint32_t channels) {
        return dr::build_gamma_ramp(object(), contrast, brightness, channels);
    }
    const uint8_t* red() { return object()->ramp.red; }
    const uint8_t* green() { return object()->ramp.green; }
    const uint8_t* blue() { return object()->ramp.blue; }
    static bool all(const uint8_t* table, uint8_t value) {
        for (int i = 0; i < 256; ++i)
            if (table[i] != value) return false;
        return true;
    }
};

}  // namespace

TEST_CASE("gamma: a contrast or brightness outside [-1, 1], or NaN, is E_INVALIDARG and writes nothing") {
    GammaFixture f;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    // 0x00151DE0-0x00151E28: FCOMP with 1.0 (TEST AH,0x41; JP: greater or unordered) and with -1.0 (TEST AH,1; JNE:
    // less or unordered), the contrast first.
    for (float bad : {1.0000001f, -1.0000001f, nan, 2.0f, -50.0f}) {
        CAPTURE(bad);
        CHECK(f.build(bad, 0.0f, dr::kGammaAll) == dr::kInvalidArgument);
        CHECK(f.build(0.0f, bad, dr::kGammaAll) == dr::kInvalidArgument);
    }
    CHECK(GammaFixture::all(f.red(), 0xAA));
    CHECK(GammaFixture::all(f.blue(), 0xAA));
    CHECK(f.at<uint32_t>(game::math::kResult) == 0xCCCCCCCCu);
}

TEST_CASE("gamma: a contrast of 1 is a step: 128 zeros, then 128 bytes of 255") {
    GammaFixture f;
    CHECK(f.build(1.0f, 0.0f, dr::kGammaRed) == 0u);
    for (int i = 0; i < 256; ++i) {
        CAPTURE(i);
        CHECK(f.red()[i] == (i < 128 ? 0 : 255));
    }
    CHECK(GammaFixture::all(f.green(), 0xAA));   // only the channel asked for
    CHECK(GammaFixture::all(f.blue(), 0xAA));
    CHECK(f.at<uint32_t>(game::math::kResult) == 0xCCCCCCCCu);   // no clamp_float ran
}

TEST_CASE("gamma: a contrast of 0 (or -0) is the identity, into the tables the channel names") {
    GammaFixture f;
    CHECK(f.build(0.0f, 0.0f, dr::kGammaAll) == 0u);
    for (int i = 0; i < 256; ++i) {
        CAPTURE(i);
        CHECK(f.red()[i] == i);
        CHECK(f.green()[i] == i);
        CHECK(f.blue()[i] == i);
    }
    // The last clamp_float stored 255.0 in the result dword.
    CHECK(f.at<float>(game::math::kResult) == 255.0f);

    GammaFixture g;
    CHECK(g.build(-0.0f, 0.0f, dr::kGammaGreen) == 0u);   // -0 is not below 0 (TEST AH,1 at 0x00151E6F)
    CHECK(g.green()[77] == 77);
    CHECK(GammaFixture::all(g.red(), 0xAA));
    GammaFixture h;
    CHECK(h.build(0.0f, 0.0f, dr::kGammaBlue) == 0u);
    CHECK(h.blue()[200] == 200);
    CHECK(GammaFixture::all(h.green(), 0xAA));
    GammaFixture n;
    CHECK(n.build(0.0f, 0.0f, 5) == 0u);   // no table for channel 5, and still S_OK
    CHECK(GammaFixture::all(n.red(), 0xAA));
    CHECK(GammaFixture::all(n.green(), 0xAA));
    CHECK(GammaFixture::all(n.blue(), 0xAA));
}

TEST_CASE("gamma: a positive contrast steepens the ramp about its middle, at the x87's 53 bits") {
    struct Expected {
        float contrast;
        int index, value;
    };
    // t = c * 128, slope = float(255 / ((255 - t) - t)), offset = float((0 - 255 t) / ((255 - t) - t)); each entry is
    // the truncation of clamp(float(i * slope + offset), 0, 255), the sum kept at 53 bits until it is stored. Where
    // marked, a float sum (float(float(i * slope) + offset)) would give the next byte.
    const Expected expected[] = {
        {0.5f, 0, 0},     {0.5f, 64, 0},     {0.5f, 100, 72},   {0.5f, 127, 126}, {0.5f, 128, 128},
        {0.5f, 191, 255}, {0.25f, 63, 41},   {0.25f, 64, 42},   {0.25f, 128, 128}, {0.25f, 222, 253},
        {0.25f, 223, 254},   // 255 at 24 bits
        {0.25f, 224, 255},
        {0.1875f, 93, 84},   // 85 at 24 bits
        {0.1875f, 162, 169}, // 170
        {0.1875f, 231, 254}, // 255
        {0.3125f, 110, 102}, // 101
    };
    for (const Expected& e : expected) {
        CAPTURE(e.contrast);
        CAPTURE(e.index);
        GammaFixture f;
        REQUIRE(f.build(e.contrast, 0.0f, dr::kGammaRed) == 0u);
        CHECK(f.red()[e.index] == e.value);
    }
}

TEST_CASE("gamma: a negative contrast flattens the ramp toward its middle") {
    // p = c * -128, q = c * 128 + 255, slope = float((q - p) * k), offset = float((255 p - q * 0) * k), k the float
    // 1/255 at 0x001C4CC8 (0x3B808081, a little above 1/255).
    struct Expected {
        float contrast;
        int index, value;
    };
    const Expected expected[] = {
        {-0.5f, 0, 64},    {-0.5f, 1, 64},   {-0.5f, 63, 95},  {-0.5f, 64, 95},  {-0.5f, 128, 127},
        {-0.5f, 254, 190}, {-0.5f, 255, 191},
        {-1.0f, 0, 128},   // 32640 k is just above 128: the slope of -k takes the rest to 127
        {-1.0f, 1, 127},   {-1.0f, 255, 127},
    };
    for (const Expected& e : expected) {
        CAPTURE(e.contrast);
        CAPTURE(e.index);
        GammaFixture f;
        REQUIRE(f.build(e.contrast, 0.0f, dr::kGammaRed) == 0u);
        CHECK(f.red()[e.index] == e.value);
    }
}

TEST_CASE("gamma: the brightness adds truncate(float(b * 255)) to each entry, clamped to 0-255") {
    struct Expected {
        float contrast, brightness;
        int index, value;
    };
    const Expected expected[] = {
        {0.0f, 0.5f, 0, 127},     // 127.5 truncates to 127
        {0.0f, 0.5f, 1, 128},     {0.0f, 0.5f, 128, 255},  {0.0f, -0.25f, 1, 0},     // -63.75 truncates to -63
        {0.0f, -0.25f, 100, 37},  {0.0f, -0.25f, 255, 192}, {0.0f, 1.0f, 0, 255},   {0.0f, -1.0f, 255, 0},
        {0.0f, 0.3f, 0, 76},      // 0.3f * 255 is 76.5000030..., stored as the float 76.5
        {0.25f, -0.25f, 128, 65}, {0.25f, -0.25f, 223, 191},
        {0.0f, -0.0f, 99, 99},    // -0 equals 0: no brightness pass (TEST AH,0x44; JNP at 0x00151FB8)
    };
    for (const Expected& e : expected) {
        CAPTURE(e.contrast);
        CAPTURE(e.brightness);
        CAPTURE(e.index);
        GammaFixture f;
        REQUIRE(f.build(e.contrast, e.brightness, dr::kGammaAll) == 0u);
        CHECK(f.red()[e.index] == e.value);
        CHECK(f.blue()[e.index] == e.value);
    }
}
