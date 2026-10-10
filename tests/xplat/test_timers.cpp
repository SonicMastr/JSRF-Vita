// xplat_request_precise_timers: timed waits keep their 1 ms resolution while the process only has hidden windows.
// Windows 11 ignores timeBeginPeriod for a process whose windows are hidden, minimised or occluded, so every timed
// wait (SDL_WaitConditionTimeout, which all kernel timed waits end in) wakes on the 15.6 ms tick; the host opts out
// with xplat_request_precise_timers (docs/superpowers/notes/2026-10-02-m3a-surface.md, "Timer resolution").
#include <doctest/doctest.h>
#include <xplat/xplat.h>

#include <cstdint>

#include "headless.h"

namespace {

// The average, in microseconds, of `count` timed waits of `wait_ms` on a condition nobody signals.
uint64_t average_wait_us(int count, uint64_t wait_ms) {
    xplat_mutex* mutex = xplat_mutex_create();
    xplat_cond* cond = xplat_cond_create();
    uint64_t total_ns = 0;
    for (int i = 0; i < count; ++i) {
        xplat_mutex_lock(mutex);
        const uint64_t start = xplat_monotonic_ns();
        xplat_cond_wait_timeout_ns(cond, mutex, wait_ms * 1'000'000);
        total_ns += xplat_monotonic_ns() - start;
        xplat_mutex_unlock(mutex);
    }
    xplat_cond_destroy(cond);
    xplat_mutex_destroy(mutex);
    return total_ns / uint64_t(count) / 1000;
}

}  // namespace

TEST_CASE("with a hidden window and precise timers requested, a 2 ms timed wait takes about 2 ms, not a 15.6 ms tick") {
    xplat_window* window = xplat_window_create("jsrf timer test", 32, 32, 1);
    if (skip_without_video(window)) return;
    REQUIRE_MESSAGE(window, xplat_last_error());
    xplat_request_precise_timers();
    // On the 15.6 ms tick the average is 15 ms or more; at 1 ms resolution it is 2 to 3 ms. 8 ms leaves room for a
    // loaded machine and still fails clearly on the tick.
    const uint64_t average_us = average_wait_us(20, 2);
    xplat_window_destroy(window);
    CHECK_MESSAGE(average_us < 8'000, "average 2 ms wait took ", average_us, " us");
}
