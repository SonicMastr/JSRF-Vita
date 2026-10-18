// Measurement windows (spec M18-D0 "Windows", D1): the frame and tick ranges the census and the scene signature report
// on, and when each opens and closes as frames are presented.
#include <doctest/doctest.h>

#include <optional>
#include <vector>

#include "measure_windows.h"

using host::MeasureWindow;
using host::WindowTracker;

TEST_CASE("M18-D1: measurement windows parse frames and ticks, and refuse anything else") {
    std::vector<MeasureWindow> w;
    REQUIRE(host::parse_measure_windows("121-1111,t3600-4400,t0-0", w));
    REQUIRE(w.size() == 3);
    CHECK(w[0] == MeasureWindow{false, 121, 1111});
    CHECK(w[1] == MeasureWindow{true, 3600, 4400});
    CHECK(w[2] == MeasureWindow{true, 0, 0});   // the game's tick counter starts at 0
    CHECK(w[0].label() == "121-1111");
    CHECK(w[1].label() == "t3600-4400");

    for (const char* bad : {"", "0-5", "9-3", "t9-3", "t-5", "t", "1-", "-1", "1-2,", ",1-2", "1-2,,3-4", "T1-2",
                            "1--2", "1-2x", " 1-2", "1.5-2", "1234567890123456789-1234567890123456789"}) {
        INFO(bad);
        w.push_back(MeasureWindow{});
        CHECK_FALSE(host::parse_measure_windows(bad, w));
        CHECK(w.empty());   // a refused list leaves nothing behind
    }
    std::string sixty_four, sixty_five;
    for (int i = 1; i <= 65; ++i) {
        std::string item = std::to_string(i) + "-" + std::to_string(i);
        if (i <= 64) sixty_four += (i > 1 ? "," : "") + item;
        sixty_five += (i > 1 ? "," : "") + item;
    }
    CHECK(host::parse_measure_windows(sixty_four, w));
    CHECK(w.size() == 64);
    CHECK_FALSE(host::parse_measure_windows(sixty_five, w));
}

TEST_CASE("M18-D1: frame windows open at their first frame and close at their last") {
    WindowTracker t({MeasureWindow{false, 3, 5}, MeasureWindow{false, 4, 4}});
    std::vector<size_t> opened, closed;
    CHECK_FALSE(t.on_frame(1, std::nullopt, opened, closed));
    CHECK_FALSE(t.on_frame(2, std::nullopt, opened, closed));
    REQUIRE(t.on_frame(3, std::nullopt, opened, closed));
    CHECK(opened == std::vector<size_t>{0});
    CHECK(closed.empty());
    REQUIRE(t.on_frame(4, std::nullopt, opened, closed));
    CHECK(opened == std::vector<size_t>{1});   // a one-frame window opens here and closes on the next frame
    CHECK(closed.empty());
    REQUIRE(t.on_frame(5, std::nullopt, opened, closed));
    CHECK(opened.empty());
    CHECK(closed == std::vector<size_t>{0, 1});
    CHECK_FALSE(t.on_frame(6, std::nullopt, opened, closed));
    CHECK(t.state(0) == WindowTracker::State::Closed);
    CHECK(t.state(1) == WindowTracker::State::Closed);
}

TEST_CASE("M18-D1: tick windows open and close on the first frame at or past their bounds") {
    // Catch-up 3 presents one frame in up to three ticks, so the bounds fall between frames.
    WindowTracker t({MeasureWindow{true, 3600, 3605}});
    std::vector<size_t> opened, closed;
    CHECK_FALSE(t.on_frame(10, std::nullopt, opened, closed));   // no game object yet: the tick is unknown
    CHECK(t.state(0) == WindowTracker::State::Waiting);
    CHECK_FALSE(t.on_frame(11, 3598u, opened, closed));
    REQUIRE(t.on_frame(12, 3601u, opened, closed));   // jumped past 3600
    CHECK(opened == std::vector<size_t>{0});
    CHECK_FALSE(t.on_frame(13, 3604u, opened, closed));
    REQUIRE(t.on_frame(14, 3607u, opened, closed));   // jumped past 3605
    CHECK(closed == std::vector<size_t>{0});
}

TEST_CASE("M18-D1: a window the run never reaches stays waiting, and one it enters stays open") {
    WindowTracker t({MeasureWindow{false, 100, 200}, MeasureWindow{false, 1, 300}});
    std::vector<size_t> opened, closed;
    for (uint64_t frame = 1; frame < 50; ++frame) t.on_frame(frame, std::nullopt, opened, closed);
    CHECK(t.state(0) == WindowTracker::State::Waiting);
    CHECK(t.state(1) == WindowTracker::State::Open);
}
