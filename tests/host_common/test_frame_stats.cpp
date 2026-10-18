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

// Spec M16-D12: with the draw-tick hook installed the line gets ", game <T> ticks/s": the mode 0 ticks per real second
// over the same window, so a run with catch-up shows both the shown rate and the logic rate. The prefix is unchanged
// (the device scripts parse "frame (\d+): ([\d.]+) fps"). Without the hook the suffix is omitted.
TEST_CASE("FrameStats appends the game's ticks per second when a tick counter is set") {
    FakeGameClock clock;
    uint64_t game_ticks_seen = 0;
    host::FrameStats stats([&clock] { return clock.ticks(); }, 300);
    stats.set_tick_counter([&game_ticks_seen] { return game_ticks_seen; });
    CHECK_FALSE(stats.on_frame(1, clock.host_ns).has_value());
    // 10.01 s: 390 frames shown (38.96 fps) while the game ran 600 ticks (59.94 ticks/s).
    clock.host_ns = 10'010'000'000;
    game_ticks_seen = 600;
    const auto line = stats.on_frame(391, clock.host_ns);
    REQUIRE(line.has_value());
    CHECK(*line == "frame 391: 38.96 fps, game QPC drift 0.00%, game 59.94 ticks/s");
    // The unchanged prefix, as a device script's "frame (\d+): ([\d.]+) fps" reads it.
    CHECK(line->rfind("frame 391: 38.96 fps, game QPC drift ", 0) == 0);
    // The next window counts from the last line, not from the start.
    clock.host_ns = 20'010'000'000;
    game_ticks_seen = 600 + 300;
    const auto second = stats.on_frame(781, clock.host_ns);
    REQUIRE(second.has_value());
    CHECK(*second == "frame 781: 39.00 fps, game QPC drift 0.00%, game 30.00 ticks/s");
}

TEST_CASE("FrameStats leaves the suffix out when no tick counter is set") {
    FakeGameClock clock;
    CHECK(line_after_ten_seconds(clock).find("ticks/s") == std::string::npos);
}

// Spec M18-D10: with a game-tick reader the line ends ", tick <k>", the game's own counter game+0x87E0, after the
// ticks/s field when there is one, and leaves it out while the game object does not exist.
TEST_CASE("M18-D10: FrameStats ends the line with the game's tick when a tick reader is set") {
    FakeGameClock clock;
    std::optional<uint32_t> tick;   // no game object yet
    host::FrameStats stats([&clock] { return clock.ticks(); }, 300);
    stats.set_game_tick([&tick] { return tick; });
    CHECK_FALSE(stats.on_frame(1, clock.host_ns).has_value());
    clock.host_ns = 10'010'000'000;
    REQUIRE(stats.on_frame(601, clock.host_ns) == "frame 601: 59.94 fps, game QPC drift 0.00%");
    tick = 3617u;
    clock.host_ns = 20'020'000'000;
    REQUIRE(stats.on_frame(1201, clock.host_ns) == "frame 1201: 59.94 fps, game QPC drift 0.00%, tick 3617");

    uint64_t game_ticks_seen = 0;
    host::FrameStats with_hook([&clock] { return clock.ticks(); }, 300);
    with_hook.set_tick_counter([&game_ticks_seen] { return game_ticks_seen; });
    with_hook.set_game_tick([&tick] { return tick; });
    clock.host_ns = 0;
    CHECK_FALSE(with_hook.on_frame(1, clock.host_ns).has_value());
    clock.host_ns = 10'010'000'000;
    game_ticks_seen = 600;
    tick = 4217u;
    const auto line = with_hook.on_frame(391, clock.host_ns);
    REQUIRE(line.has_value());
    CHECK(*line == "frame 391: 38.96 fps, game QPC drift 0.00%, game 59.94 ticks/s, tick 4217");
    CHECK(line->rfind("frame 391: 38.96 fps", 0) == 0);   // the prefix device scripts parse is unchanged
}
