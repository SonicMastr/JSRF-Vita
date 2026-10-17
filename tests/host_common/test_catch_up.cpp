// The logic catch-up policy (spec M16-D12, host_common/pacing/catch_up.h) on a fake clock: which pacing-mode-0 ticks
// are left unpresented so that the game's fixed 1/60 s ticks keep their rate while the shown frames are slower.
#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>

#include "pacing/catch_up.h"

using host::pacing::CatchUpPolicy;

namespace {

constexpr uint64_t kMs = 1'000'000;
constexpr uint64_t kPeriod = CatchUpPolicy::kTickPeriodNs;

// One simulated run: every tick costs `present_cost` when presented and `skip_cost` when left unpresented, and the
// policy is asked once per tick with the clock at that moment, as the draw-tick hook asks it.
struct Run {
    uint64_t ticks = 0;
    uint64_t shown = 0;
    uint64_t skipped = 0;
    uint32_t longest_unpresented_run = 0;
    uint64_t elapsed_ns = 0;
};

Run simulate(CatchUpPolicy& policy, uint64_t start_ns, uint64_t duration_ns, uint64_t present_cost,
             uint64_t skip_cost) {
    Run run;
    uint64_t now = start_ns;
    uint32_t unpresented = 0;
    while (now < start_ns + duration_ns) {
        const bool skip = policy.should_skip_present(now, false);
        ++run.ticks;
        if (skip) {
            ++run.skipped;
            ++unpresented;
            run.longest_unpresented_run = std::max(run.longest_unpresented_run, unpresented);
            now += skip_cost;
        } else {
            ++run.shown;
            unpresented = 0;
            now += present_cost;
        }
    }
    run.elapsed_ns = now - start_ns;
    return run;
}

}  // namespace

TEST_CASE("catch-up: the tick period is one NTSC field, 1e9 / 59.94 ns (spec M16-D12)") {
    CHECK(kPeriod == 16'683'350);
}

TEST_CASE("catch-up: at 60 shown frames a second it never skips") {
    CatchUpPolicy policy(3);
    // Exactly one period a tick (vblank-locked), then a little faster than it.
    const Run locked = simulate(policy, 1'000 * kMs, 10'000 * kMs, kPeriod, 5 * kMs);
    CHECK(locked.skipped == 0);
    CHECK(locked.ticks > 590);
    CatchUpPolicy faster(3);
    CHECK(simulate(faster, 0, 10'000 * kMs, 16 * kMs, 5 * kMs).skipped == 0);
}

TEST_CASE("catch-up: the first tick anchors the clock and is presented") {
    CatchUpPolicy policy(3);
    CHECK_FALSE(policy.should_skip_present(123'456'789'000, false));
}

TEST_CASE("catch-up: a 26 ms shown frame (GPU bound) keeps the game at 59.94 ticks a second") {
    CatchUpPolicy policy(3);
    const Run run = simulate(policy, 0, 10'000 * kMs, 26 * kMs, 5 * kMs);
    const double seconds = double(run.elapsed_ns) / 1e9;
    CHECK(double(run.ticks) / seconds == doctest::Approx(59.94).epsilon(0.015));
    // Each shown frame costs 26 ms and each unpresented tick 5 ms, so a tick lasts 16.68 ms on average when
    // 26 + 5k = 16.68 (1 + k): k = 0.80 unpresented ticks a shown frame, 1.80 ticks a shown frame. (Without the
    // unpresented ticks' own cost it would be 26 / 16.68 = 1.56.)
    const double ticks_per_shown = double(run.ticks) / double(run.shown);
    CHECK(ticks_per_shown > 1.6);
    CHECK(ticks_per_shown < 1.9);
    CHECK(run.longest_unpresented_run <= 2);
}

TEST_CASE("catch-up: a shown frame of 1/n the tick rate or slower is bounded by the cap n") {
    for (uint32_t cap = 1; cap <= 4; ++cap) {
        CAPTURE(cap);
        CatchUpPolicy policy(cap);
        // 80 ms a shown frame is far below 60 / cap shown frames a second, so the policy would skip every tick.
        const Run run = simulate(policy, 0, 20'000 * kMs, 80 * kMs, 5 * kMs);
        CHECK(run.longest_unpresented_run == cap - 1);
        CHECK(double(run.ticks) / double(run.shown) <= double(cap) + 0.01);
    }
}

TEST_CASE("catch-up: n = 1 never skips") {
    CatchUpPolicy policy(1);
    const Run run = simulate(policy, 0, 10'000 * kMs, 26 * kMs, 5 * kMs);
    CHECK(run.skipped == 0);
    CHECK(run.ticks == run.shown);
}

TEST_CASE("catch-up: more than 250 ms between ticks re-anchors, so a loading screen leaves no debt") {
    CatchUpPolicy policy(3);
    uint64_t now = 0;
    CHECK_FALSE(policy.should_skip_present(now, false));
    // Steady state first: a tick every 26 ms builds a lag that skips.
    bool skipped_before = false;
    for (int i = 0; i < 20; ++i) {
        now += 26 * kMs;
        skipped_before = policy.should_skip_present(now, false) || skipped_before;
    }
    CHECK(skipped_before);
    // 300 ms with no tick (a mode 1 or 2 screen, or a stall): the next tick starts over, presented, and so does
    // the one after it unless the lag has grown again.
    now += 300 * kMs;
    CHECK_FALSE(policy.should_skip_present(now, false));
    now += 10 * kMs;
    CHECK_FALSE(policy.should_skip_present(now, false));
}

TEST_CASE("catch-up: exactly 250 ms between ticks does not re-anchor (more than 250 ms does)") {
    CatchUpPolicy policy(3);
    CHECK_FALSE(policy.should_skip_present(0, false));
    // 250 ms later the lag is 250 ms - 16.7 ms, far above one period: skipped, the anchor kept.
    CHECK(policy.should_skip_present(250 * kMs, false));
    CatchUpPolicy over(3);
    CHECK_FALSE(over.should_skip_present(0, false));
    CHECK_FALSE(over.should_skip_present(250 * kMs + 1, false));
}

TEST_CASE("catch-up: a hitch under 250 ms is clamped to n periods and paid back without a burst") {
    CatchUpPolicy policy(3);
    uint64_t now = 0;
    uint32_t unpresented = 0;
    uint32_t longest = 0;
    uint64_t skipped_after_hitch = 0;
    // 60 shown frames a second, steady: no lag.
    for (int i = 0; i < 100; ++i) {
        CHECK_FALSE(policy.should_skip_present(now, false));
        now += kPeriod;
    }
    // A hitch: 220 ms is 13 periods of debt, but the debt is clamped to 3 periods. (The gap since the last tick stays
    // under the 250 ms that would re-anchor instead.)
    now += 220 * kMs;
    for (int i = 0; i < 40; ++i) {
        const bool skip = policy.should_skip_present(now, false);
        unpresented = skip ? unpresented + 1 : 0;
        longest = std::max(longest, unpresented);
        if (skip) ++skipped_after_hitch;
        now += skip ? 5 * kMs : kPeriod;
    }
    CHECK(longest <= 2);
    // 3 periods of debt (50 ms), each skipped tick (5 ms instead of 16.68 ms) pays back 11.7 ms: about 3 to 5 skips,
    // not the 13 the whole hitch would ask for.
    CHECK(skipped_after_hitch >= 3);
    CHECK(skipped_after_hitch <= 5);
    // And it is back to presenting every tick.
    for (int i = 0; i < 20; ++i) {
        CHECK_FALSE(policy.should_skip_present(now, false));
        now += kPeriod;
    }
}

TEST_CASE("catch-up: a 2 s stall re-anchors and does not skip afterwards") {
    CatchUpPolicy policy(3);
    uint64_t now = 0;
    for (int i = 0; i < 50; ++i) {
        CHECK_FALSE(policy.should_skip_present(now, false));
        now += kPeriod;
    }
    now += 2'000 * kMs;
    const Run after = simulate(policy, now, 3'000 * kMs, kPeriod, 5 * kMs);
    CHECK(after.skipped == 0);
}

TEST_CASE("catch-up: the game's own unpresented ticks are respected and counted in the run") {
    CatchUpPolicy policy(3);   // at most 2 unpresented ticks in a row
    uint64_t now = 0;
    CHECK_FALSE(policy.should_skip_present(now, false));
    // A hitch of 100 ms, then ticks one period apart so that the lag (clamped to 3 periods) stays at 50 ms. The game
    // leaves two ticks unpresented itself (an event transition): the policy never answers "skip" for them, since the
    // flag is already set, but counts them.
    now += 100 * kMs;
    CHECK_FALSE(policy.should_skip_present(now, true));
    now += kPeriod;
    CHECK_FALSE(policy.should_skip_present(now, true));
    // The lag still asks for a skip, but two ticks in a row are already unpresented: this one is shown.
    now += kPeriod;
    CHECK_FALSE(policy.should_skip_present(now, false));
    // A tick was presented: the run starts over and the lag asks for a skip again.
    now += kPeriod;
    CHECK(policy.should_skip_present(now, false));
}

TEST_CASE("catch-up: fast unpresented ticks bank at most one period of credit") {
    CatchUpPolicy policy(3);
    uint64_t now = 0;
    CHECK_FALSE(policy.should_skip_present(now, false));
    // An event transition: the game leaves 30 ticks unpresented itself, each costing only its update (5 ms), so the game
    // runs ahead of the tick rate by 30 x 11.7 ms. Without a floor that credit would hold catch-up off for about a
    // second of slow frames afterwards.
    for (int i = 0; i < 30; ++i) {
        now += 5 * kMs;
        CHECK_FALSE(policy.should_skip_present(now, true));
    }
    // Then GPU-bound shown frames of 26 ms: the lag passes one period after at most two of them (one period of credit,
    // then 9.3 ms of debt a frame), so the policy asks for a skip within the first four ticks.
    bool skipped = false;
    for (int i = 0; i < 4 && !skipped; ++i) {
        now += 26 * kMs;
        skipped = policy.should_skip_present(now, false);
    }
    CHECK(skipped);
}

TEST_CASE("catch-up: a game's unpresented tick that the policy did not ask for is never answered with a skip") {
    CatchUpPolicy policy(4);
    CHECK_FALSE(policy.should_skip_present(0, false));
    CHECK_FALSE(policy.should_skip_present(200 * kMs, true));
}

TEST_CASE("catch-up: the counters report ticks and the skips asked for") {
    CatchUpPolicy policy(3);
    const Run run = simulate(policy, 0, 5'000 * kMs, 26 * kMs, 5 * kMs);
    CHECK(policy.ticks_seen() == run.ticks);
    CHECK(policy.skips_asked() == run.skipped);
}
