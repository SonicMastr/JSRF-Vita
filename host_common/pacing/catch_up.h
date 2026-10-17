#pragma once
// Logic catch-up (spec M16-D12, user ruling of 2026-10-17): the policy that decides, at every pacing-mode-0 tick, whether
// the tick is left unpresented so the next update runs at once.
//
// The game runs one fixed logic tick per main-loop turn (0x00013A80) and presents every tick, so a port that shows a
// frame every 26 ms plays at 60 / (26 / 16.68) = 38 ticks a second: about 64 % speed (full-speed facts note, "Logic
// catch-up"). A tick whose Present is skipped (game+0x74, the game's own flag, set by the draw-tick hook) costs the
// update only, so some ticks per second can run without a shown frame and the game keeps its 59.94 ticks a second.
//
// The tick rate is 59.94 Hz: the game is designed for 60 Hz and the vblank source runs the NTSC field rate
// (xd3d8 vblank source; facts note). The policy keeps an anchor and counts ticks since it: tick k is due at
// anchor + (k - 1) * period, and the lag is how far behind that the hook runs. It is a pure class; the clock is the
// caller's (the hook passes xplat_monotonic_ns(), the tests a fake).
#include <cstdint>

namespace host::pacing {

class CatchUpPolicy {
public:
    // One NTSC field, 1e9 / 59.94 = 16,683,350.0 ns (rounded; the error is 0.02 ns a tick).
    static constexpr uint64_t kTickPeriodNs = 16'683'350;
    // Pacing modes 1 and 2 (loading screens) run without the hook, so a longer silence than this is a stretch the
    // tick rate did not govern (or a stall), not a slow tick: a tick takes 17 to 60 ms on the Vita.
    static constexpr uint64_t kReanchorGapNs = 250'000'000;

    // `max_ticks_per_frame` is the --catch-up value n: the most game ticks per shown frame, so at most n - 1 ticks in a
    // row are left unpresented. 1 never skips.
    explicit CatchUpPolicy(uint32_t max_ticks_per_frame)
        : max_ticks_per_frame_(max_ticks_per_frame ? max_ticks_per_frame : 1) {}

    // Called at every mode-0 tick, after the update and before the draw, with the clock's time now and whether the game
    // has already set its own "no Present this tick" flag. Returns true when this tick should be left unpresented too.
    // The flag the game set is never cleared and never answered with true; but its tick counts in the run.
    bool should_skip_present(uint64_t now_ns, bool game_leaves_unpresented);

    uint64_t ticks_seen() const { return ticks_seen_; }
    uint64_t skips_asked() const { return skips_asked_; }

private:
    uint32_t max_ticks_per_frame_;
    bool anchored_ = false;
    uint64_t last_call_ns_ = 0;
    uint64_t anchor_ns_ = 0;
    uint64_t ticks_since_anchor_ = 0;   // k: this tick's number since the anchor, 1-based
    uint32_t unpresented_run_ = 0;      // ticks in a row, the game's own and ours, left unpresented
    uint64_t ticks_seen_ = 0;
    uint64_t skips_asked_ = 0;
};

}  // namespace host::pacing
