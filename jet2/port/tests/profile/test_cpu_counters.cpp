// The line of the core's event counters (profile/cpu_counters.h).
#include <doctest.h>

#include <string>

#include "cpu_counters.h"

using jet2::profile::counter_set;
using jet2::profile::CounterTotals;
using jet2::profile::CounterValues;

namespace {

// Every counter moved on by the same frame: 8 M cycles, 1 M waiting for code, 2 M for data, 4 M instructions, 25,000
// and 50,000 misses, 10,000 mispredicted branches.
CounterValues frame_later(CounterValues v) {
    const uint32_t steps[] = {1000000, 2000000, 4000000, 25000, 50000, 10000};
    v.cycles += 8000000;
    for (int i = 0; i < jet2::profile::kCounterEvents; i++) v.events[i] += steps[i];
    return v;
}

const char * const kLine =
    "cpu counters device: 2 frames, a frame: 8.00 M cycles, waiting for code 12.5%, waiting for data 25.0%, "
    "instructions 4000.0 K, code misses 25.0 K, data misses 50.0 K, mispredicted branches 10.0 K";

}  // namespace

TEST_CASE("cpu counters: a line a second with the averages a frame") {
    CounterTotals totals;
    char line[320] = "";
    CounterValues now;
    now.cycles = 12345;   // what was counted before the first frame ended is in no frame
    CHECK_FALSE(totals.frame(*counter_set(1), now, 1000, "device", line, sizeof line));
    now = frame_later(now);
    CHECK_FALSE(totals.frame(*counter_set(1), now, 500000, "device", line, sizeof line));
    now = frame_later(now);
    REQUIRE(totals.frame(*counter_set(1), now, 1001000, "device", line, sizeof line));
    CHECK(std::string(line) == kLine);
    // the next second starts from nothing
    now = frame_later(now);
    CHECK_FALSE(totals.frame(*counter_set(1), now, 1500000, "device", line, sizeof line));
    now = frame_later(now);
    REQUIRE(totals.frame(*counter_set(1), now, 2002000, "device", line, sizeof line));
    CHECK(std::string(line) == kLine);
}

TEST_CASE("cpu counters: a counter that wrapped counts on") {
    CounterTotals totals;
    char line[320] = "";
    CounterValues now;
    now.cycles = 0xFFFFFFF0u;
    for (uint32_t & event : now.events) event = 0xFFFFFF00u;
    totals.frame(*counter_set(1), now, 0, "device", line, sizeof line);
    now = frame_later(now);
    totals.frame(*counter_set(1), now, 400000, "device", line, sizeof line);
    now = frame_later(now);
    REQUIRE(totals.frame(*counter_set(1), now, 1000000, "device", line, sizeof line));
    CHECK(std::string(line) == kLine);
}

TEST_CASE("cpu counters: the second set has its own words, and a second without a cycle divides by nothing") {
    CounterTotals totals;
    char line[320] = "";
    const CounterValues still;
    totals.frame(*counter_set(2), still, 0, "render", line, sizeof line);
    REQUIRE(totals.frame(*counter_set(2), still, 1000000, "render", line, sizeof line));
    CHECK(std::string(line) ==
          "cpu counters render: 1 frames, a frame: 0.00 M cycles, translating code addresses 0.0%, translating data "
          "addresses 0.0%, waiting to write 0.0%, in barriers 0.0%, lines from another core 0.0 K, lines from memory "
          "0.0 K");
}

TEST_CASE("cpu counters: only 1 and 2 name a set") {
    CHECK(counter_set(0) == nullptr);
    CHECK(counter_set(1) != nullptr);
    CHECK(counter_set(2) != nullptr);
    CHECK(counter_set(3) == nullptr);
}
