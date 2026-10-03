// The pacing line (spec M3a §5.4, criterion 3; plan ruling P5).
#include <doctest/doctest.h>

#include "frame_stats.h"

TEST_CASE("FrameStats reports fps and QPC drift every 600 frames") {
    host::FrameStats stats;
    // 600 frames over exactly 10.01 s of host time: 59.94 fps. The QPC replacement is driven by the same host
    // clock, so its drift is 0.
    CHECK_FALSE(stats.on_frame(1, 0).has_value());
    CHECK_FALSE(stats.on_frame(599, 9'000'000'000).has_value());
    const auto line = stats.on_frame(601, 10'010'000'000);
    REQUIRE(line.has_value());
    CHECK(*line == "frame 601: 59.94 fps, game QPC drift 0.00%");
    CHECK_FALSE(stats.on_frame(602, 10'020'000'000).has_value());
}
