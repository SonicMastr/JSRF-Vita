// The QueryPerformanceCounter replacement (spec M3a-D6): host time in units of the Xbox's 733.33 MHz counter.
#include <doctest/doctest.h>
#include <xapi/time.h>
#include <xplat/xplat.h>

#include <chrono>
#include <cmath>
#include <string>

#include "guest_block.h"

using test_support::g;
#include <thread>

TEST_CASE("performance_ticks_from_ns converts exactly and does not overflow") {
    CHECK(xapi::performance_ticks_from_ns(0) == 0);
    CHECK(xapi::performance_ticks_from_ns(1'000'000'000) == 733'333'333);   // one second
    CHECK(xapi::performance_ticks_from_ns(3'000'000'000) == 2'199'999'999);
    // 30 days: ns * 733333333 would overflow 64 bits after about 25 s; the split conversion must not.
    const uint64_t thirty_days_ns = 30ull * 86'400 * 1'000'000'000;
    CHECK(xapi::performance_ticks_from_ns(thirty_days_ns) == 30ull * 86'400 * 733'333'333);
    CHECK(xapi::performance_ticks_from_ns(1'500'000'000) == 1'099'999'999);   // the half second rounds down
}

TEST_CASE("QueryPerformanceCounter advances at 733.33 MHz of host time and never goes back") {
    test_support::GuestBlock block;   // the counter is written to a guest LARGE_INTEGER (spec M14-D3)
    int64_t first = 0, second = 0;
    CHECK(xapi::QueryPerformanceCounter(g(&first)) == 1);   // TRUE
    const uint64_t host_start = xplat_monotonic_ns();
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    CHECK(xapi::QueryPerformanceCounter(g(&second)) == 1);
    const double host_s = double(xplat_monotonic_ns() - host_start) / 1e9;
    const double game_s = double(second - first) / double(xapi::kXboxPerformanceFrequency);
    CHECK(second > first);
    // Both clocks measured the same 50 ms (the game's reads and the host's are microseconds apart), so the ratio is 1.
    // A plain ratio check: doctest::Approx(host_s).epsilon(0.10) would allow +/-10% of (1 + host_s) seconds, which is
    // about 2 to 3 times the value being compared.
    CHECK(std::abs(game_s / host_s - 1.0) <= 0.10);
}

TEST_CASE("time_replacements registers QueryPerformanceCounter as stdcall") {
    const auto& table = xapi::time_replacements();
    REQUIRE(table.size() == 1);
    CHECK(std::string(table[0].name) == "QueryPerformanceCounter");
    CHECK(table[0].function == reinterpret_cast<const void*>(&xapi::QueryPerformanceCounter));
    CHECK(table[0].conv == xkrnl::CallConv::Stdcall);
}
