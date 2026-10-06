// The x87 seam's portable bodies (spec M10-D2), with no exact hooks installed: angles from atan2, scaled and rounded
// with x86's rules. The values are chosen away from rounding ties, where the portable and exact bodies agree.
#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <limits>

#include "game/x87.h"

using game::x87::atan2_to_angle;

namespace {

int32_t g_hook_calls = 0;
int32_t fake_atan2_to_angle(double, double, float) {
    ++g_hook_calls;
    return 1234;
}

}  // namespace

TEST_CASE("x87: atan2_to_angle is atan2(y, x) times the scale, rounded to nearest") {
    game::x87::set_exact_hooks(nullptr);
    CHECK(atan2_to_angle(0.0, 1.0, 2.0f) == 0);
    CHECK(atan2_to_angle(1.0, 1.0, 2.0f) == 2);      // pi/4 * 2 = 1.57
    CHECK(atan2_to_angle(1.0, 0.0, 2.0f) == 3);      // pi/2 * 2 = 3.14
    CHECK(atan2_to_angle(0.0, -1.0, 2.0f) == 6);     // pi * 2 = 6.28
    CHECK(atan2_to_angle(-0.0, -1.0, 2.0f) == -6);   // -pi: the sign of zero picks the quadrant, as FPATAN does
    CHECK(atan2_to_angle(-1.0, -1.0, 2.0f) == -5);   // -3pi/4 * 2 = -4.71
    // The game's binary angles: 65536 per turn, so a quarter turn is 16384.
    const float binary = float(65536.0 / (2.0 * 3.14159265358979323846));
    CHECK(atan2_to_angle(1.0, 0.0, binary) == 16384);
    CHECK(atan2_to_angle(-1.0, 0.0, binary) == -16384);
}

TEST_CASE("x87: out-of-range and NaN angles give 0x80000000") {
    game::x87::set_exact_hooks(nullptr);
    CHECK(atan2_to_angle(1.0, 0.0, 1e10f) == std::numeric_limits<int32_t>::min());
    CHECK(atan2_to_angle(std::numeric_limits<double>::quiet_NaN(), 1.0, 2.0f) == std::numeric_limits<int32_t>::min());
}

TEST_CASE("x87: an installed exact hook replaces the portable body, and removing it restores it") {
    const game::x87::ExactHooks hooks = {&fake_atan2_to_angle};
    game::x87::set_exact_hooks(&hooks);
    g_hook_calls = 0;
    CHECK(atan2_to_angle(1.0, 1.0, 2.0f) == 1234);
    CHECK(g_hook_calls == 1);
    game::x87::set_exact_hooks(nullptr);
    CHECK(atan2_to_angle(1.0, 1.0, 2.0f) == 2);
}
