// no_fog.h: with the Fog setting off, the pixel shaders' fog factor is 1 (no fog) at every distance that is drawn.
#include <doctest.h>

#include <cmath>
#include <cstring>

#include "no_fog.h"

namespace {

float float_of(uint32_t word) {
    float value;
    std::memcpy(&value, &word, sizeof value);
    return value;
}

float saturate(float value) { return value < 0 ? 0 : value > 1 ? 1 : value; }

}  // namespace

TEST_CASE("no fog: the linear factor is 1 at every distance, as the bank's programs compute it") {
    const jet2::device::NoFog none = jet2::device::no_fog();
    const float scale = 1 / (float_of(none.end) - float_of(none.start));   // tools/jet2shaders/translate.py rule_linear_fog
    for (float distance = 0; distance <= 200000; distance += 12.5f) {
        CAPTURE(distance);
        CHECK(saturate(distance * -scale + float_of(none.end) * scale) == 1.0f);
    }
}

TEST_CASE("no fog: the exponential factors show no fog in 8 bits of colour") {
    const jet2::device::NoFog none = jet2::device::no_fog();
    CHECK(float_of(none.density) > 0);
    for (float distance = 0; distance <= 200000; distance += 12.5f) {
        CAPTURE(distance);
        const float depth = distance * float_of(none.density);
        CHECK(saturate(std::exp(-depth)) > 1 - 0.5f / 255);
        CHECK(saturate(std::exp(-depth * depth)) > 1 - 0.5f / 255);
    }
}
