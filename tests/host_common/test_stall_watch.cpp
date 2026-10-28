// Spec M19-D15 part 2: the stall watch. The render loop's idle turns look at the game's tick counter; when it has not moved
// for the threshold the watch says so once, then again at each repeat interval up to a small cap, and starts over when the
// tick moves. (The device's s65 hang left no log line after the last file read; this is what the next one logs.)
#include <doctest/doctest.h>

#include <optional>

#include "pacing/stall_watch.h"

using host::pacing::StallWatch;

namespace {
constexpr uint64_t kSecond = 1'000'000'000;
}

TEST_CASE("a tick that keeps moving never stalls") {
    StallWatch watch(5 * kSecond, 10 * kSecond);
    for (uint32_t i = 0; i < 100; ++i) CHECK_FALSE(watch.update(i * kSecond, std::optional<uint32_t>(i)));
}

TEST_CASE("a tick that stops is reported at the threshold, then at each repeat, three times in all") {
    StallWatch watch(5 * kSecond, 10 * kSecond);
    CHECK_FALSE(watch.update(0, 7));
    CHECK_FALSE(watch.update(4 * kSecond + 900'000'000, 7));
    CHECK(watch.update(5 * kSecond, 7));
    CHECK(watch.reports() == 1);
    CHECK(watch.stalled_ns(5 * kSecond) == 5 * kSecond);
    CHECK_FALSE(watch.update(14 * kSecond, 7));
    CHECK(watch.update(15 * kSecond, 7));
    CHECK_FALSE(watch.update(24 * kSecond, 7));
    CHECK(watch.update(25 * kSecond, 7));
    CHECK(watch.reports() == 3);
    CHECK_FALSE(watch.update(100 * kSecond, 7));   // the cap: a log is not a flood
}

TEST_CASE("the tick moving again starts a new episode") {
    StallWatch watch(5 * kSecond, 10 * kSecond);
    CHECK_FALSE(watch.update(0, 7));
    CHECK(watch.update(6 * kSecond, 7));
    CHECK_FALSE(watch.update(7 * kSecond, 8));   // moved: the clock for the next episode starts here
    CHECK_FALSE(watch.update(11 * kSecond, 8));
    CHECK(watch.update(12 * kSecond, 8));
    CHECK(watch.reports() == 1);
}

TEST_CASE("no game object yet (no tick) is not a stall") {
    StallWatch watch(5 * kSecond, 10 * kSecond);
    for (uint64_t t = 0; t < 60; ++t) CHECK_FALSE(watch.update(t * kSecond, std::nullopt));
    CHECK_FALSE(watch.update(61 * kSecond, 3));   // the first tick starts the watch
    CHECK(watch.update(66 * kSecond, 3));
}
