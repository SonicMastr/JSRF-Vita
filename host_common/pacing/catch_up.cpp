#include "pacing/catch_up.h"

namespace host::pacing {

bool CatchUpPolicy::should_skip_present(uint64_t now_ns, bool game_leaves_unpresented) {
    ++ticks_seen_;
    // First tick, or a stretch with no mode-0 tick: start over. The next tick is on time by definition and no debt
    // from before the stretch is paid back.
    if (!anchored_ || now_ns - last_call_ns_ > kReanchorGapNs) {
        anchored_ = true;
        anchor_ns_ = now_ns;
        ticks_since_anchor_ = 0;
        unpresented_run_ = 0;
    }
    last_call_ns_ = now_ns;

    ++ticks_since_anchor_;
    // Tick k is due at anchor + (k - 1) * period. Signed: running ahead of the rate (a vblank-locked 60 Hz) is negative.
    int64_t lag_ns = int64_t(now_ns - anchor_ns_) - int64_t((ticks_since_anchor_ - 1) * kTickPeriodNs);
    // Credit is kept to one period. Ticks the game leaves unpresented itself (event transitions) cost only their update
    // and run ahead of the rate; without a floor that credit would hold catch-up off for many slow frames afterwards.
    // Shown frames wait on the vblank grid, so in steady state the lag only moves with the update's jitter, and the
    // floor never brings it within reach of a skip.
    if (lag_ns < -int64_t(kTickPeriodNs)) {
        anchor_ns_ -= uint64_t(-int64_t(kTickPeriodNs) - lag_ns);
        lag_ns = -int64_t(kTickPeriodNs);
    }

    const bool behind = lag_ns >= int64_t(kTickPeriodNs);
    const bool run_has_room = unpresented_run_ + 1 < max_ticks_per_frame_;   // run < n - 1
    const bool skip = behind && !game_leaves_unpresented && run_has_room;

    // After a hitch the game drops the excess instead of fast-forwarding: the debt is at most n periods, so a long
    // frame is paid back over a few ticks, never in a burst longer than n - 1 (the run cap).
    const int64_t clamp_ns = int64_t(max_ticks_per_frame_) * int64_t(kTickPeriodNs);
    if (lag_ns > clamp_ns) anchor_ns_ += uint64_t(lag_ns - clamp_ns);

    if (skip || game_leaves_unpresented) {
        ++unpresented_run_;
    } else {
        unpresented_run_ = 0;
    }
    if (skip) ++skips_asked_;
    return skip;
}

}  // namespace host::pacing
