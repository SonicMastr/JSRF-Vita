// The translation's x87 rounding (game/recomp/ops.h x87_round, x87_to_int, x87_int64_to_double): the fast paths give
// the library-call definition's result bit for bit, the sign of a zero included, on every edge and on random doubles.
#include <doctest/doctest.h>
#include <game/recomp/ops.h>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <random>
#include <vector>

namespace {

using game::recomp::x87_int64_to_double;
using game::recomp::x87_round;
using game::recomp::x87_round_reference;
using game::recomp::x87_to_int;

uint64_t bits(double v) {
    uint64_t b;
    std::memcpy(&b, &v, sizeof b);
    return b;
}

double from_bits(uint64_t b) {
    double v;
    std::memcpy(&v, &b, sizeof v);
    return v;
}

// The control word with RC = `mode` (bits 10-11), PC = 53 bits, all exceptions masked.
uint16_t control(unsigned mode) {
    return uint16_t(0x027F | (mode << 10));
}

std::vector<double> edge_values() {
    return {0.0, -0.0, 0.25, -0.25, 0.5, -0.5, 0.75, -0.75, 1.0, -1.0, 1.5, -1.5, 2.5, -2.5, 3.5, -3.5,
            0.4999999999999999, -0.4999999999999999, 0.5000000000000001, 1.4999999999999998,
            2147483647.0, 2147483647.5, 2147483646.5, 2147483648.0, -2147483647.0, -2147483647.5,
            -2147483648.0, -2147483648.5, -2147483649.0, 4294967296.5, 4503599627370495.5,
            4503599627370496.0, 4503599627370497.0, -4503599627370495.5, 9007199254740993.0,
            9223372036854775807.0, 9223372036854775808.0, -9223372036854775808.0, 1e300, -1e300,
            std::numeric_limits<double>::denorm_min(), -std::numeric_limits<double>::denorm_min(),
            std::numeric_limits<double>::min(), std::numeric_limits<double>::infinity(),
            -std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN(),
            32767.5, 32768.0, -32768.5, 40000.0};
}

// A double with a random sign, an exponent within 2^-30..2^40 of 1 and a random significand: every magnitude the
// fast paths split on (below 1/2, below 2^31, below 2^52) occurs often.
double random_double(std::mt19937_64& rng, int i) {
    const uint64_t r = rng();
    const uint64_t exponent = uint64_t(1023 - 30 + int((r >> 52) % 71));
    const uint64_t significand = r & 0x000FFFFFFFFFFFFFull;
    double v = from_bits(((r >> 63) << 63) | (exponent << 52) | significand);
    // Every fourth value is moved onto a tie or an integer, where the modes differ the most.
    if ((i & 3) == 0) v = std::floor(v) + 0.5;
    if ((i & 3) == 1) v = std::floor(v);
    return v;
}

// The store's definition before the fast paths: the rounded value through the range check and a plain conversion.
template <int Bits>
int64_t to_int_reference(double v, uint16_t ctl) {
    const double r = x87_round_reference(v, ctl);
    const double limit = std::ldexp(1.0, Bits - 1);
    if (!(r >= -limit && r < limit)) return int64_t(uint64_t(1) << (Bits - 1));
    return int64_t(r);
}

int64_t to_int64_reference(double v, uint16_t ctl) {
    const double r = x87_round_reference(v, ctl);
    if (!(r >= -9223372036854775808.0 && r < 9223372036854775808.0)) return INT64_MIN;
    return int64_t(r);
}

}  // namespace

TEST_CASE("x87_round: every mode on the edges equals the definition, bit for bit") {
    for (unsigned mode = 0; mode < 4; ++mode) {
        for (const double v : edge_values()) {
            const double fast = x87_round(v, control(mode));
            const double ref = x87_round_reference(v, control(mode));
            INFO("mode " << mode << " value " << v);
            if (std::isnan(ref)) CHECK(std::isnan(fast));
            else CHECK(bits(fast) == bits(ref));
        }
    }
}

TEST_CASE("x87_round: random doubles of every scale equal the definition") {
    std::mt19937_64 rng(0x87);
    for (int i = 0; i < 400000; ++i) {
        const double v = random_double(rng, i);
        for (unsigned mode = 0; mode < 4; ++mode) {
            const double fast = x87_round(v, control(mode));
            const double ref = x87_round_reference(v, control(mode));
            if (bits(fast) != bits(ref)) {
                INFO("mode " << mode << " value " << v);
                CHECK(bits(fast) == bits(ref));
                return;
            }
        }
    }
}

TEST_CASE("x87_to_int: 16, 32 and 64 bits equal the definition on the edges and on random doubles") {
    std::mt19937_64 rng(0x1F);
    std::vector<double> values = edge_values();
    for (int i = 0; i < 100000; ++i) values.push_back(random_double(rng, i));
    for (const double v : values) {
        for (unsigned mode = 0; mode < 4; ++mode) {
            const uint16_t ctl = control(mode);
            INFO("mode " << mode << " value " << v);
            CHECK(x87_to_int<16>(v, ctl) == to_int_reference<16>(v, ctl));
            CHECK(x87_to_int<32>(v, ctl) == to_int_reference<32>(v, ctl));
            CHECK(x87_to_int<64>(v, ctl) == to_int64_reference(v, ctl));
        }
    }
}

TEST_CASE("x87_int64_to_double: equals the conversion on both sides of the int32 range") {
    std::mt19937_64 rng(0x64);
    std::vector<int64_t> values = {0, 1, -1, 2147483647, 2147483648ll, -2147483648ll, -2147483649ll, INT64_MAX, INT64_MIN,
                                   9007199254740993ll, -9007199254740993ll};
    for (int i = 0; i < 100000; ++i) values.push_back(int64_t(rng()) >> (rng() % 64));
    for (const int64_t v : values) {
        INFO("value " << v);
        CHECK(bits(x87_int64_to_double(v)) == bits(double(v)));
    }
}

// FPREM's remainder and condition bits (spec M22-R3): exact_fmod is std::fmod bit for bit; the status keeps the
// definition's quotient bits.
TEST_CASE("exact_fmod: equals std::fmod bit for bit on edges and random operands") {
    using game::recomp::exact_fmod;
    const double two_pi = 6.283185307179586;
    std::vector<double> values = {0.0, -0.0, 1.0, -1.0, 2.0, -2.0, 4.0, -4.0, 3.5, 0.1, 7.0, two_pi, -two_pi, 100.0,
                                  1e10, 1e15, 1e300, 1e-300, std::numeric_limits<double>::min(),
                                  std::numeric_limits<double>::denorm_min(), std::numeric_limits<double>::infinity(),
                                  -std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN(),
                                  std::numeric_limits<double>::max(), 9007199254740993.0, 0.3, 1234.5678};
    for (const double a : values) {
        for (const double b : values) {
            const double got = exact_fmod(a, b);
            const double want = std::fmod(a, b);
            INFO("a " << a << " b " << b);
            if (std::isnan(want)) CHECK(std::isnan(got));
            else CHECK(bits(got) == bits(want));
        }
    }
    std::mt19937_64 rng(0xF0);
    for (int i = 0; i < 600000; ++i) {
        const double a = random_double(rng, i) * (i % 5 == 0 ? 1e8 : 1.0);
        const double b = random_double(rng, i + 7);
        // Also the game's typical shape: an angle and 2 pi, and operands sharing an exponent.
        const double pairs[3][2] = {{a, b}, {a, two_pi}, {a, std::fabs(a) * 0.75}};
        for (const auto& p : pairs) {
            const double got = exact_fmod(p[0], p[1]);
            const double want = std::fmod(p[0], p[1]);
            if (bits(got) != bits(want) && !(std::isnan(got) && std::isnan(want))) {
                INFO("a " << p[0] << " b " << p[1]);
                CHECK(bits(got) == bits(want));
            }
        }
    }
}

TEST_CASE("x87_remainder_status: the quotient's low bits equal the library definition") {
    using game::recomp::x87_remainder_status;
    std::mt19937_64 rng(0x51);
    for (int i = 0; i < 200000; ++i) {
        const double a = random_double(rng, i) * (i % 3 == 0 ? 1e6 : 1.0);
        const double b = random_double(rng, i + 3);
        for (const bool nearest : {false, true}) {
            const double q = nearest ? std::nearbyint(a / b) : std::trunc(a / b);
            const uint32_t low = std::isfinite(q) ? uint32_t(std::fmod(std::fabs(q), 8.0)) : 0;
            uint16_t want = 0;
            if (low & 4) want |= 0x0100;
            if (low & 2) want |= 0x4000;
            if (low & 1) want |= 0x0200;
            const uint16_t got = x87_remainder_status(0xFFFF, a, b, nearest) & 0x4700;
            if (got != want) {
                INFO("a " << a << " b " << b << " nearest " << nearest);
                CHECK(got == want);
            }
        }
    }
}

TEST_CASE("exact_fmod: equals std::fmod bit for bit over signs, zeros, denormals, gaps and the game's ranges") {
    using game::recomp::exact_fmod;
    std::mt19937_64 rng(0xF0D);
    std::vector<double> specials = {0.0, -0.0, 1.0, -1.0, 2.0, 6.283185307179586, -6.283185307179586, 3.141592653589793,
                                    0.5, 1e-310, -1e-310, 1e300, -1e300, 4.0, -4.0, 8.0, 7.999999999999999,
                                    std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity(),
                                    std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::min(),
                                    std::numeric_limits<double>::max(), 2.0e19, 1.8446744073709552e19};
    auto same = [](double a, double b) {
        const double x = exact_fmod(a, b), y = std::fmod(a, b);
        if (std::isnan(y)) return std::isnan(x);
        return bits(x) == bits(y);
    };
    for (double a : specials) for (double b : specials) { INFO(a << " fmod " << b); CHECK(same(a, b)); }
    for (int i = 0; i < 400000; ++i) {
        double a = random_double(rng, i), b = random_double(rng, i + 1);
        if (i % 5 == 0) b = 6.283185307179586 * double(1 + rng() % 4);   // angle wrapping
        if (i % 7 == 0) a *= 1e6;                                         // large gaps
        if (i % 11 == 0) a = -a;
        INFO(a << " fmod " << b);
        if (!same(a, b)) { CHECK(same(a, b)); return; }
    }
}
