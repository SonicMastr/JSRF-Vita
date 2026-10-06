// The hybrid host's exact x87 sequences (spec M10-D2): the same results as the portable bodies away from rounding
// ties, where only the x87 itself decides, and installed in place of them at boot. The tests run on the host thread,
// whose x87 control word is the Windows default (53-bit precision, round to nearest), the same as the game's.
#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <cstring>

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

// The angles 0x0014C910 builds its table from: entry e is float(16e * float(pi) / 32768), with pi through FLDPI and
// FSTP dword (0x40490FDB); the product is exact in a double, so one rounding to float is the original's.
TEST_CASE("x87 exact: sin_cos agrees with the portable body at every angle of the angle table") {
    game::x87::set_exact_hooks(nullptr);
    const float pi = 3.14159265358979323846f;
    int differences = 0;
    for (uint32_t entry = 0; entry < 4096; ++entry) {
        const float angle = float(double(entry * 16) * double(pi) * (1.0 / 32768.0));
        const game::x87::SinCos exact = game::hybrid::exact_sin_cos(angle);
        const game::x87::SinCos portable = game::x87::sin_cos(angle);
        if (std::memcmp(&exact, &portable, sizeof exact) != 0) {   // bit for bit: two floats, no padding
            ++differences;
            MESSAGE("entry " << entry << ": x87 (" << exact.sin << ", " << exact.cos << "), portable ("
                             << portable.sin << ", " << portable.cos << ")");
        }
    }
    CHECK(differences == 0);
}

TEST_CASE("x87 exact: installing the hooks routes game::x87 to the x87") {
    game::x87::set_exact_hooks(nullptr);
    CHECK(game::x87::exact_hooks() == nullptr);
    game::hybrid::install_exact_x87();
    // Away from a tie the two bodies agree, so the routing is checked by the hook installed, not by a result.
    const game::x87::ExactHooks* hooks = game::x87::exact_hooks();
    REQUIRE(hooks != nullptr);
    CHECK(hooks->atan2_to_angle == &game::hybrid::exact_atan2_to_angle);
    CHECK(hooks->sin_cos == &game::hybrid::exact_sin_cos);
    CHECK(game::x87::atan2_to_angle(1.0, 0.0, 2.0f) == 3);   // pi/2 * 2 = 3.14..., through the installed hook
    game::x87::set_exact_hooks(nullptr);
}
