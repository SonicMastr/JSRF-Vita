// The look-then-wait both sides of the call ring use before they sleep in the kernel (calls/spin.h, spec M30-D7).
#include <stdint.h>

#include "doctest.h"
#include "spin.h"

namespace {

// A clock that counts its reads and moves `step_us` at each.
struct CountedClock {
    uint64_t now_us = 1000;
    uint64_t step_us = 0;
    uint32_t reads = 0;
    uint64_t operator()() {
        reads++;
        now_us += step_us;
        return now_us;
    }
};

}  // namespace

TEST_CASE("spin: what is already there costs no clock read") {
    // the device thread asks before every record it plays: a clock read there was 4000 reads a frame, and one costs
    // 0.7 us on the Vita
    CountedClock clock;
    uint32_t looks = 0;
    CHECK(jet2::calls::spin_for(clock, 50, [&] { return ++looks == 1; }));
    CHECK(looks == 1);
    CHECK(clock.reads == 0);
}

TEST_CASE("spin: what comes while it looks is taken without a sleep") {
    CountedClock clock;
    clock.step_us = 1;
    uint32_t looks = 0;
    CHECK(jet2::calls::spin_for(clock, 50, [&] { return ++looks == 200; }));
    CHECK(looks == 200);
    CHECK(clock.reads >= 2);    // the start, and every 64 looks
    CHECK(clock.reads <= 6);    // not every look
}

TEST_CASE("spin: it gives up after its time") {
    CountedClock clock;
    clock.step_us = 10;
    uint32_t looks = 0;
    CHECK_FALSE(jet2::calls::spin_for(clock, 50, [&] { looks++; return false; }));
    CHECK(clock.now_us >= 1000 + 50);
    CHECK(looks >= 64);
    CHECK(looks <= 1 + 64 * 6);
}
