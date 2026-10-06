// The hybrid host's exact x87 sequences (spec M10-D2): the same results as the portable bodies away from rounding
// ties, and, at a tie, the result of the x87 itself. The tests run on the host thread, whose x87 control word is the
// Windows default (53-bit precision, round to nearest), the same as the game's.
#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>

#include "game/hybrid/x87_exact.h"
#include "game/x87.h"

namespace {

// Pseudo-random doubles in [-1000, 1000] from a fixed LCG.
double next_value(uint32_t& state) {
    state = state * 1664525u + 1013904223u;
    return (double(state) / 4294967296.0 - 0.5) * 2000.0;
}

}  // namespace

TEST_CASE("x87 exact: atan2_to_angle agrees with the portable body except within 1e-9 of a rounding tie") {
    game::x87::set_exact_hooks(nullptr);
    const float binary = float(65536.0 / (2.0 * 3.14159265358979323846));
    uint32_t state = 0x5EED1234;
    int compared = 0, near_tie = 0;
    for (int i = 0; i < 200000; ++i) {
        const double y = next_value(state), x = next_value(state);
        const double product = std::atan2(y, x) * double(binary);
        const double distance_to_tie = std::fabs(product - std::floor(product) - 0.5);
        if (distance_to_tie < 1e-9) {
            ++near_tie;
            continue;
        }
        ++compared;
        const int32_t exact = game::hybrid::exact_atan2_to_angle(y, x, binary);
        const int32_t portable = game::x87::atan2_to_angle(y, x, binary);
        if (exact != portable)
            FAIL("atan2_to_angle(" << y << ", " << x << "): x87 " << exact << ", portable " << portable);
    }
    MESSAGE(compared << " angles compared, " << near_tie << " near a tie skipped");
    CHECK(compared > 199000);
}

TEST_CASE("x87 exact: installing the hooks routes game::x87 to the x87") {
    game::hybrid::install_exact_x87();
    CHECK(game::x87::atan2_to_angle(1.0, 1.0, 2.0f) == game::hybrid::exact_atan2_to_angle(1.0, 1.0, 2.0f));
    CHECK(game::x87::atan2_to_angle(1.0, 0.0, 2.0f) == 3);
    game::x87::set_exact_hooks(nullptr);
}
