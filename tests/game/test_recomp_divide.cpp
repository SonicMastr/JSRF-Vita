// The translation's DIV and IDIV helpers (game/recomp/ops.h): the quotient and remainder x86 leaves, for a dividend
// whose high half (EDX) is zero or EAX's sign (XOR EDX,EDX / CDQ before the division: the 32-bit fast path) and for any
// other high half (the 64-bit division), checked against the 64-bit arithmetic x86 defines.
#include <doctest/doctest.h>
#include <game/recomp/ops.h>
#include <cstdint>
#include <vector>

namespace {

const std::vector<uint32_t>& samples() {
    static const std::vector<uint32_t> values = {0u, 1u, 2u, 3u, 7u, 10u, 255u, 256u, 1000u, 0x7FFFu, 0x8000u, 0xFFFFu,
                                                 0x10000u, 0x12345678u, 0x7FFFFFFEu, 0x7FFFFFFFu, 0x80000000u,
                                                 0x80000001u, 0x9ABCDEF0u, 0xFFFFFFFEu, 0xFFFFFFFFu};
    return values;
}

}  // namespace

TEST_CASE("Recomp DIV: the 32-bit and 64-bit dividends leave x86's quotient and remainder") {
    for (const uint32_t high : {0u, 1u, 3u, 0x1234u}) {
        for (const uint32_t low : samples()) {
            for (const uint32_t divisor : samples()) {
                if (divisor == 0) continue;
                const uint64_t dividend = (uint64_t(high) << 32) | low;
                if (dividend / divisor > 0xFFFFFFFFu) continue;   // x86's #DE, which stops the run
                uint32_t eax = low, edx = high;
                game::recomp::div32(eax, edx, divisor, 0);
                INFO(high << ":" << low << " / " << divisor);
                CHECK(eax == uint32_t(dividend / divisor));
                CHECK(edx == uint32_t(dividend % divisor));
            }
        }
    }
}

TEST_CASE("Recomp IDIV: CDQ's sign-extended and other dividends leave x86's quotient and remainder") {
    for (const uint32_t low : samples()) {
        const uint32_t sign = (low & 0x80000000u) ? 0xFFFFFFFFu : 0u;
        for (const uint32_t high : {sign, 0u, 0xFFFFFFFFu, 1u, 0xFFFFFFFEu}) {
            for (const uint32_t divisor : samples()) {
                const int32_t d = int32_t(divisor);
                if (d == 0) continue;
                const int64_t dividend = int64_t((uint64_t(high) << 32) | low);
                if (dividend == INT64_MIN && d == -1) continue;
                const int64_t q = dividend / d;
                if (q > INT32_MAX || q < INT32_MIN) continue;   // x86's #DE (INT_MIN / -1 among them), which stops
                uint32_t eax = low, edx = high;
                game::recomp::idiv32(eax, edx, divisor, 0);
                INFO(high << ":" << low << " / " << d);
                CHECK(eax == uint32_t(int32_t(q)));
                CHECK(edx == uint32_t(int32_t(dividend % d)));
            }
        }
    }
}
