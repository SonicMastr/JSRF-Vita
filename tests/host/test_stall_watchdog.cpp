// The normal-mode stall watchdog's decision (spec M8-D4): one report per stretch of 15 s with no presented frame.
#include <doctest/doctest.h>

#include "runtime/stall_watchdog.h"

using host::runtime::StallLogic;

namespace {
constexpr uint64_t kSecond = 1'000'000'000;
}

TEST_CASE("stall watchdog: nothing counts before the first frame") {
    StallLogic logic(15 * kSecond);
    CHECK_FALSE(logic.stalled(0, 0));
    CHECK_FALSE(logic.stalled(0, 100 * kSecond));   // a slow boot is not a stall
}

TEST_CASE("stall watchdog: 15 s without a new frame is reported once, and it re-arms when frames resume") {
    StallLogic logic(15 * kSecond);
    CHECK_FALSE(logic.stalled(1, 0));
    CHECK_FALSE(logic.stalled(1, 14 * kSecond));
    CHECK(logic.stalled(1, 15 * kSecond));
    CHECK_FALSE(logic.stalled(1, 16 * kSecond));    // once per stall
    CHECK_FALSE(logic.stalled(1, 60 * kSecond));
    CHECK_FALSE(logic.stalled(2, 61 * kSecond));    // frames resume: the count restarts here
    CHECK_FALSE(logic.stalled(2, 75 * kSecond));
    CHECK(logic.stalled(2, 76 * kSecond));
}

TEST_CASE("stall watchdog: steady frames are never a stall") {
    StallLogic logic(15 * kSecond);
    for (uint64_t s = 0; s < 120; ++s) CHECK_FALSE(logic.stalled(s * 60 + 1, s * kSecond));
}

TEST_CASE("stall watchdog: the log line names the last frame, the time and the dump") {
    CHECK(host::runtime::format_stall_line(2401, 15, "C:/logs/jsrf-stall-1.dmp") ==
          "stall: no frame presented for 15 s after frame 2401; minidump C:/logs/jsrf-stall-1.dmp");
}
