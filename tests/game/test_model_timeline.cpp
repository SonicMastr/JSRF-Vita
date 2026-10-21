// The emitter's timelines: a particle's scalar (0x000619D0) and colour (0x000613F0), on guest memory holding an emitter,
// a few particles, the constants and an angle table. The expected values are worked by hand or from an independent model
// of the instruction sequence (Python doubles and numpy float32).
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>

#include "model_fixture.h"

namespace md = game::model;
using test_support::bits_of;

namespace {

struct TimelineFixture : test_support::ModelFixture {
    // Component 0's keys 1, 3, 10 at the times 0, 3, 5, 8; modes 0 and 0; the first particle (age given) with offset 0.5.
    TimelineFixture() {
        md::Definition& d = emitter().definition;
        d.key_values[0][0] = 1.0f;
        d.key_values[1][0] = 3.0f;
        d.key_values[2][0] = 10.0f;
        d.component_times[0][0] = 0;
        d.component_times[1][0] = 3;
        d.component_times[2][0] = 5;
        d.component_times[3][0] = 8;
        d.component_modes[0][0] = 0;
        d.component_modes[1][0] = 0;
        at<float>(kOffsets) = 0.5f;
    }
    double value(int32_t age) {
        particle(0).age = age;
        return md::component_value(&emitter(), 0, 0);
    }
};

}  // namespace

TEST_CASE("model timeline: a component holds its first key, blends to the second, holds it, blends to the third") {
    TimelineFixture f;
    CHECK(f.value(-5) == 1.5);   // before the first time: the first key plus the offset
    CHECK(f.value(0) == 1.5);    // at it
    CHECK(f.value(5) == 3.5);    // between the second and third times: the second key held
    CHECK(f.value(4) == 3.5);
    CHECK(f.value(9) == 1.5);    // after the last: the first key again
    CHECK(f.value(8) == 10.5);   // the last span's end, fraction 1: the third key
}

TEST_CASE("model timeline: the first span blends linearly by a fraction rounded to a float") {
    TimelineFixture f;
    // 1 / 3 is stored as a float, 0.3333333432674408; (1 - f) * 1 + f * 3 + 0.5 in doubles.
    CHECK(f.value(1) == 2.1666666865348816);
    CHECK(f.value(3) == 3.5);   // the span's end, fraction 1: 0 * 1 + 1 * 3 + 0.5
    CHECK(f.value(2) == (1.0 - double(0.6666667f)) * 1.0 + double(0.6666667f) * 3.0 + 0.5);
}

TEST_CASE("model timeline: the second span uses the second and third keys and the second mode") {
    TimelineFixture f;
    f.emitter().definition.component_times[2][0] = 10;
    f.emitter().definition.component_times[3][0] = 20;
    CHECK(f.value(15) == 7.0);   // (1 - 0.5) * 3 + 0.5 * 10 + 0.5
}

TEST_CASE("model timeline: modes 1 and 2 ease by the sine and by one minus the cosine of the fraction's angle") {
    TimelineFixture f;
    // The fraction 0.5 gives 0.5 * 90 * 182.04445 = 8192.0002, truncated to 8192 (table entry 512).
    f.set_angle(8192, 0.8f, 0.6f);
    f.emitter().definition.component_modes[0][0] = 1;
    // sin * (3 - 1) + 1 + 0.5 with the sine the float 0.800000011920929.
    f.emitter().definition.component_times[1][0] = 2;
    CHECK(f.value(1) == 3.100000023841858);
    f.emitter().definition.component_modes[0][0] = 2;
    CHECK(f.value(1) == 2.299999952316284);   // (1 - 0.6000000238418579) * 2 + 1 + 0.5
    // The second span with the sine: 0.8 * (10 - 3) + 3 + 0.5.
    f.emitter().definition.component_times[2][0] = 4;
    f.emitter().definition.component_times[3][0] = 6;
    f.emitter().definition.component_modes[1][0] = 1;
    CHECK(f.value(5) == 9.100000083446503);
}

TEST_CASE("model timeline: any other mode gives the offset alone, added to +0.0") {
    TimelineFixture f;
    f.emitter().definition.component_modes[0][0] = 7;
    CHECK(f.value(1) == 0.5);
    f.at<float>(test_support::ModelFixture::kOffsets) = -0.0f;
    const double zero = f.value(1);
    uint64_t b;
    std::memcpy(&b, &zero, 8);
    CHECK(b == 0u);   // the 0.0 the function loaded first plus -0.0 is +0.0
}

TEST_CASE("model timeline: components and particles index the offsets and the keys") {
    TimelineFixture f;
    md::Definition& d = f.emitter().definition;
    d.key_values[0][2] = 100.0f;
    d.component_times[0][2] = 5;
    // Particle 3, component 2: offset index 3 * 3 + 2 = 11.
    f.at<float>(test_support::ModelFixture::kOffsets + 4 * 11) = 0.25f;
    f.particle(3).age = 1;
    CHECK(md::component_value(&f.emitter(), 3, 2) == 100.25);
}

namespace {

struct ColourFixture : test_support::ModelFixture {
    // Keys (10, 20, 30, 40), (50, 60, 70, 80), (90, 100, 110, 120) at the times 0, 10, 20, 30; modes 0 and 0.
    ColourFixture() {
        md::Definition& d = emitter().definition;
        const int32_t keys[3][4] = {{10, 20, 30, 40}, {50, 60, 70, 80}, {90, 100, 110, 120}};
        std::memcpy(d.colour_keys, keys, sizeof keys);
        d.colour_times[0] = 0;
        d.colour_times[1] = 10;
        d.colour_times[2] = 20;
        d.colour_times[3] = 30;
        d.colour_modes[0] = 0;
        d.colour_modes[1] = 0;
        emitter().alpha = 1.0f;
    }
    uint32_t colour(int32_t age) {
        particle(0).age = age;
        return md::particle_colour(&emitter(), 0);
    }
};

}  // namespace

TEST_CASE("model timeline: a colour holds a key and packs its channels, the first in the top byte") {
    ColourFixture f;
    CHECK(f.colour(0) == 0x0A141E28u);    // before the first time: key 0 (10, 20, 30, 40)
    CHECK(f.colour(-3) == 0x0A141E28u);
    CHECK(f.colour(15) == 0x323C4650u);   // between the second and third times: key 1
    CHECK(f.colour(20) == 0x323C4650u);
    CHECK(f.colour(31) == 0x5A646E78u);   // after the last: key 2
}

TEST_CASE("model timeline: a held key's channels are not masked, so a large one spills into the next") {
    ColourFixture f;
    f.emitter().definition.colour_keys[0][1] = 0x1234;
    f.emitter().definition.colour_keys[0][3] = -1;
    // ((10 << 8 | 0x1234) << 8 | 30) << 8 | 0xFFFFFFFF.
    CHECK(f.colour(0) == ((((10u << 8) | 0x1234u) << 8 | 30u) << 8 | 0xFFFFFFFFu));
}

TEST_CASE("model timeline: a blend truncates each channel from the double fraction, and masks them to 16 bits") {
    ColourFixture f;
    // Age 5 of 0..10: the fraction 0.5: 30, 40, 50, 60.
    CHECK(f.colour(5) == 0x1E28323Cu);
    // Age 3 of 10: the fraction is the double 0.3 (not rounded to a float), and each channel the truncation of the double
    // sum a * (1 - f) + b * f.
    const double f3 = 3.0 / 10.0;
    const double rest = 1.0 - f3;
    const auto channel = [&](int a, int b) { return uint32_t(int64_t(double(a) * rest + double(b) * f3)) & 0xFFFFu; };
    const uint32_t expected = (((channel(10, 50) << 8 | channel(20, 60)) << 8 | channel(30, 70)) << 8) | channel(40, 80);
    CHECK(f.colour(3) == expected);
    // A channel that goes negative keeps its low word: key 0 channel 0 = 10, key 1 = -300, age 5: -145 -> 0xFF6F.
    f.emitter().definition.colour_keys[1][0] = -300;
    CHECK(f.colour(5) == ((((0xFF6Fu << 8) | 0x28u) << 8 | 0x32u) << 8 | 0x3Cu));
}

TEST_CASE("model timeline: colour modes 1 and 2 ease by the sine and by one minus the cosine") {
    ColourFixture f;
    f.set_angle(8192, 0.75f, 0.25f);   // the fraction 0.5
    f.emitter().definition.colour_modes[0] = 1;
    // channel = trunc(0.75 * (b - a) + a): (10, 50) -> 40; (20, 60) -> 50; (30, 70) -> 60; (40, 80) -> 70.
    CHECK(f.colour(5) == 0x28323C46u);
    f.emitter().definition.colour_modes[0] = 2;
    // (1 - 0.25) = 0.75 too.
    CHECK(f.colour(5) == 0x28323C46u);
    f.set_angle(8192, 0.5f, 0.875f);
    // (1 - 0.875) = 0.125: (10, 50) -> 15; (20, 60) -> 25; (30, 70) -> 35; (40, 80) -> 45.
    CHECK(f.colour(5) == 0x0F19232Du);
}

TEST_CASE("model timeline: any other colour mode gives every channel the span's length") {
    ColourFixture f;
    f.emitter().definition.colour_modes[0] = 9;
    // 10 - 0 = 10 for every channel.
    CHECK(f.colour(5) == 0x0A0A0A0Au);
}

TEST_CASE("model timeline: the top byte is scaled by the alpha unless it is exactly 1.0") {
    ColourFixture f;
    f.emitter().alpha = 0.5f;
    // The top byte 10 * 0.5 = 5, the rest kept.
    CHECK(f.colour(0) == 0x05141E28u);
    f.emitter().alpha = 0.0f;
    CHECK(f.colour(0) == 0x00141E28u);
    // 0x3F800001 is not 1.0: 10 * 1.0000001 = 10.000001 -> 10.
    f.emitter().alpha = 1.00000012f;
    CHECK(f.colour(0) == 0x0A141E28u);
    // A top byte of 200 times 1.5 = 300: the low word 300 = 0x12C, shifted up by 24 keeps 0x2C.
    f.emitter().definition.colour_keys[0][0] = 200;
    f.emitter().alpha = 1.5f;
    CHECK(f.colour(0) == 0x2C141E28u);
}
