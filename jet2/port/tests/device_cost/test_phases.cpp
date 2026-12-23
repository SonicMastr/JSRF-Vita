#include <string>

#include "doctest.h"
#include "phases.h"

using jet2::device::Phases;

TEST_CASE("a frame is split at its first draw and at its present") {
    Phases phases;
    char line[200];
    // the first present only starts the clock
    phases.present_begin(1000);
    CHECK_FALSE(phases.present_end(2000, line, sizeof line));
    CHECK(phases.waiting_for_draw());
    phases.first_draw(12000);   // 10 ms of update
    CHECK_FALSE(phases.waiting_for_draw());
    phases.first_draw(20000);   // a later draw changes nothing
    phases.present_begin(42000);   // 30 ms of draws
    CHECK_FALSE(phases.present_end(47000, line, sizeof line));   // 5 ms of present
    // a frame without a draw is all update; the line comes after a second
    phases.present_begin(1057000);
    CHECK(phases.present_end(1058000, line, sizeof line));
    CHECK(std::string(line) == "frame phases: 2 frames, a frame: update 510.0 ms, draw 15.0 ms, present 3.0 ms");
}
