// The token watchdog's decision (spec M4b-D10, amendment A2): stuck after the limit with no hand-off and no clock move,
// while a thread holds the token and is not pacing.
#include <doctest/doctest.h>

#include "lockstep/watchdog.h"

using host::lockstep::WatchdogLogic;

TEST_CASE("the watchdog fires after the limit without progress, and progress or pacing restarts it") {
    WatchdogLogic w(10'000);
    xkrnl::LockstepProgress p;
    p.progress = 5;
    p.has_holder = true;
    p.holder_id = 8;
    CHECK_FALSE(w.stuck(p, 0));
    CHECK_FALSE(w.stuck(p, 9'999));
    CHECK(w.stuck(p, 10'000));
    p.progress = 6;                    // a hand-off or a clock move
    CHECK_FALSE(w.stuck(p, 10'001));
    CHECK_FALSE(w.stuck(p, 20'000));
    CHECK(w.stuck(p, 20'001));
    p.pacing = true;                   // a paced holder sleeping until host time catches up is not stuck
    CHECK_FALSE(w.stuck(p, 40'000));
    p.pacing = false;
    CHECK_FALSE(w.stuck(p, 40'001));   // the limit counts from here
    CHECK(w.stuck(p, 50'001));
    p.has_holder = false;              // an idle token is the deadlock report's business
    CHECK_FALSE(w.stuck(p, 90'000));
}

TEST_CASE("the watchdog line names the thread, the EIP and its symbol (spec M4b-D10)") {
    CHECK(host::lockstep::format_stuck_line(8, 0x0013B190, "FUN_0013b180+0x10") ==
          "lockstep: token held by thread 8 for 10 s at EIP 0x0013B190 [FUN_0013b180+0x10]");
}
