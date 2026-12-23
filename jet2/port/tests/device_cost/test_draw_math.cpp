// Tests of jet2/port/device/draw_math.h.
#include <cmath>
#include <cstdint>
#include <initializer_list>

#include "doctest.h"

#include "draw_math.h"

using namespace jet2::device;

TEST_CASE("ceil_to_int is the ceiling of every value a scissor can hold") {
    for (float x : { 0.0f, -0.0f, 0.25f, 0.5f, 0.999999f, 1.0f, 1.000001f, 543.5f, 544.0f, 959.99994f, 960.0f,
                     -0.25f, -0.5f, -1.0f, -1.5f, -959.5f, 16777215.0f, 16777216.0f, -16777216.0f, 1e-30f, -1e-30f })
        CHECK(ceil_to_int(x) == int32_t(std::ceil(x)));
    // a sweep of eighths over the sizes of render targets, both signs
    for (int eighths = -8 * 4096; eighths <= 8 * 4096; eighths++) {
        const float x = float(eighths) / 8.0f;
        CHECK(ceil_to_int(x) == int32_t(std::ceil(x)));
    }
}
