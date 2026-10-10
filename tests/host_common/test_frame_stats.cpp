// The pacing line (spec M3a §5.4, criterion 3; plan ruling P5). The game's tick count comes from an injected source
// (in the host: a call through the game's own QueryPerformanceCounter entry), so these tests use fake clocks.
#include <doctest/doctest.h>
#include <xapi/time.h>

#include "frame_stats.h"

namespace {

// A stand-in for the game's QueryPerformanceCounter: it reads the test's "host clock" and runs `speed` times as fast
// as the 733.33 MHz counter the game assumes.
struct FakeGameClock {
    uint64_t host_ns = 0;
    uint64_t speed = 1;
    uint64_t ticks() const { return xapi::performance_ticks_from_ns(host_ns) * speed; }
};

// 600 frames over exactly 10.01 s of host time: 59.94 fps. Returns the line logged at frame 601.
std::string line_after_ten_seconds(FakeGameClock& clock) {
    host::FrameStats stats([&clock] { return clock.ticks(); });
    clock.host_ns = 0;
    CHECK_FALSE(stats.on_frame(1, clock.host_ns).has_value());
    clock.host_ns = 9'000'000'000;
    CHECK_FALSE(stats.on_frame(599, clock.host_ns).has_value());
    clock.host_ns = 10'010'000'000;
    const auto line = stats.on_frame(601, clock.host_ns);
    REQUIRE(line.has_value());
    clock.host_ns = 10'020'000'000;
    CHECK_FALSE(stats.on_frame(602, clock.host_ns).has_value());
    return *line;
}

}  // namespace

TEST_CASE("FrameStats reports fps and QPC drift every 600 frames") {
    FakeGameClock clock;   // ticks at exactly the Xbox frequency, so the game's time equals host time
    CHECK(line_after_ten_seconds(clock) == "frame 601: 59.94 fps, game QPC drift 0.00%");
}

TEST_CASE("FrameStats shows a game clock that runs too fast as positive drift") {
    FakeGameClock clock;
    clock.speed = 3;   // what the unpatched RDTSC would look like, roughly: 3 times too many ticks
    CHECK(line_after_ten_seconds(clock) == "frame 601: 59.94 fps, game QPC drift 200.00%");
}

TEST_CASE("FrameStats supports short device windows and resets each interval") {
    FakeGameClock clock;
    host::FrameStats stats([&clock] { return clock.ticks(); }, 30);
    CHECK_FALSE(stats.on_frame(11, clock.host_ns).has_value());
    clock.host_ns = 29'000'000'000;
    CHECK_FALSE(stats.on_frame(40, clock.host_ns).has_value());
    clock.host_ns = 30'000'000'000;
    REQUIRE(stats.on_frame(41, clock.host_ns) ==
            "frame 41: 1.00 fps, game QPC drift 0.00%");
    clock.host_ns = 44'500'000'000;
    CHECK_FALSE(stats.on_frame(70, clock.host_ns).has_value());
    clock.host_ns = 45'000'000'000;
    REQUIRE(stats.on_frame(71, clock.host_ns) ==
            "frame 71: 2.00 fps, game QPC drift 0.00%");
}
