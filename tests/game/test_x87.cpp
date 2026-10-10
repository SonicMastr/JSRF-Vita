// The x87 seam's portable bodies (spec M10-D2), with no exact hooks installed: angles from atan2, scaled and rounded
// with x86's rules. The values are chosen away from rounding ties, where the portable and exact bodies agree.
#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>

#include "game/x87.h"

using game::x87::atan2_to_angle;

namespace {

int32_t g_hook_calls = 0;
int32_t fake_atan2_to_angle(double, double, float) {
    ++g_hook_calls;
    return 1234;
}
game::x87::SinCos fake_sin_cos(float) {
    ++g_hook_calls;
    return {0.25f, 0.5f};
}

uint32_t bits_of(float f) {
    uint32_t b;
    std::memcpy(&b, &f, 4);
    return b;
}

}  // namespace

TEST_CASE("x87: portable counters exclude exact hooks and disabled calls") {
    struct Restore {
        ~Restore() { game::x87::set_exact_hooks(nullptr); game::x87::set_portable_counting(false); }
    } restore;
    using namespace game::x87;
    set_exact_hooks(nullptr);
    reset_portable_counts();
    set_portable_counting(true);
    CHECK(atan2_to_angle(1.0, 0.0, 2.0f) == 3);
    CHECK(sin_cos(0.0f).cos == 1.0f);
    auto counts = portable_counts();
    CHECK(counts[size_t(PortableSequence::Atan2ToAngle)] == 1);
    CHECK(counts[size_t(PortableSequence::SinCos)] == 1);
    const ExactHooks exact{&fake_atan2_to_angle, &fake_sin_cos};
    set_exact_hooks(&exact);
    CHECK(atan2_to_angle(1.0, 0.0, 2.0f) == 1234);
    CHECK(sin_cos(0.0f).cos == 0.5f);
    CHECK(portable_counts() == counts);
    set_exact_hooks(nullptr);
    set_portable_counting(false);
    CHECK(atan2_to_angle(1.0, 0.0, 2.0f) == 3);
    CHECK(portable_counts() == counts);
    reset_portable_counts();
    CHECK(portable_counts() == PortableCounts{});
    CHECK(std::strcmp(portable_sequence_name(PortableSequence::SinCos), "sin_cos") == 0);
}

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

TEST_CASE("x87: sin_cos rounds the sine and the cosine of the float angle to floats") {
    game::x87::set_exact_hooks(nullptr);
    const game::x87::SinCos zero = game::x87::sin_cos(0.0f);
    CHECK(bits_of(zero.sin) == 0u);
    CHECK(bits_of(zero.cos) == 0x3F800000u);
    // The float nearest pi (0x40490FDB) is above pi by 8.74e-8: its sine is that, negated.
    const game::x87::SinCos pi = game::x87::sin_cos(3.14159265358979323846f);
    CHECK(bits_of(pi.sin) == 0xB3BBBD2Eu);   // -8.742278e-8
    CHECK(bits_of(pi.cos) == 0xBF800000u);
    // The angle of the table's entry 0x155 (0x3F05E90F, 0.5230874): sine 0x3EFFC5F3, cosine 0x3F5DC497.
    const game::x87::SinCos some = game::x87::sin_cos(0.52308744f);
    CHECK(bits_of(some.sin) == 0x3EFFC5F3u);
    CHECK(bits_of(some.cos) == 0x3F5DC497u);
}

TEST_CASE("x87: an installed exact hook replaces the portable body, and removing it restores it") {
    const game::x87::ExactHooks hooks = {&fake_atan2_to_angle, &fake_sin_cos};
    game::x87::set_exact_hooks(&hooks);
    g_hook_calls = 0;
    CHECK(atan2_to_angle(1.0, 1.0, 2.0f) == 1234);
    CHECK(game::x87::sin_cos(1.0f).cos == 0.5f);
    CHECK(g_hook_calls == 2);
    game::x87::set_exact_hooks(nullptr);
    CHECK(atan2_to_angle(1.0, 1.0, 2.0f) == 2);
    CHECK(game::x87::sin_cos(0.0f).cos == 1.0f);
}
