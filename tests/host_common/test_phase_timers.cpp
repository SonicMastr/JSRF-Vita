// --game-phase-timers (spec M18-D1) on a fake clock and synthetic idle clocks: the update, draw and swap phases of each
// tick, each CPU's idle time inside the draw phase, and the line the render thread logs every 30 presented frames.
#include <doctest/doctest.h>

#include <string>

#include "pacing/phase_timers.h"

using host::pacing::CpuIdle;
using host::pacing::PhaseTimers;
using host::pacing::PhaseWindow;

namespace {

constexpr uint64_t kMs = 1'000'000;

CpuIdle idle(uint64_t cpu0_us, uint64_t cpu1_us, uint64_t cpu2_us) {
    CpuIdle i;
    i.cpus = 3;
    i.idle_us[0] = cpu0_us;
    i.idle_us[1] = cpu1_us;
    i.idle_us[2] = cpu2_us;
    return i;
}

// One presented tick: the hook at `start`, Swap's entry after `draw_ms`, its exit after `swap_ms` more. Each CPU gains
// `idle_us` of idle during the draw phase.
uint64_t presented_tick(PhaseTimers& t, uint64_t start, uint64_t draw_ms, uint64_t swap_ms, uint32_t tick,
                        uint64_t frame, CpuIdle& clocks, const uint64_t idle_us[3]) {
    t.on_draw_tick(start, clocks, tick);
    for (int c = 0; c < 3; ++c) clocks.idle_us[c] += idle_us[c];
    t.on_swap_entry(start + draw_ms * kMs, clocks);
    t.on_swap_exit(start + (draw_ms + swap_ms) * kMs, frame);
    return start + (draw_ms + swap_ms) * kMs;
}

}  // namespace

TEST_CASE("M18-D1: phase timers split a presented tick into update, draw and swap, with each CPU's draw-phase idle") {
    PhaseTimers t(3);
    CpuIdle clocks = idle(1000, 2000, 3000);
    const uint64_t idle_us[3] = {500, 4000, 12000};
    // Ticks 100-102, frames 50-52: 12 ms of draw, 1 ms of swap, then 7 ms of update before the next hook.
    uint64_t now = 10 * kMs;
    now = presented_tick(t, now, 12, 1, 100, 50, clocks, idle_us) + 7 * kMs;
    PhaseWindow w;
    CHECK_FALSE(t.take_window(w));   // nothing finished yet
    now = presented_tick(t, now, 12, 1, 101, 51, clocks, idle_us) + 7 * kMs;
    presented_tick(t, now, 14, 3, 102, 52, clocks, idle_us);
    REQUIRE(t.take_window(w));
    CHECK_FALSE(t.take_window(w));   // taken once
    CHECK(w.updates == 2);          // the first tick's update began before the timers saw anything
    CHECK(w.draws == 3);
    CHECK(w.swaps == 3);
    CHECK(host::pacing::format_phase_line(w) ==
          "phases: update 7.00, draw 12.67, swap 1.67 ms a tick; draw-phase idle cpu0 0.50, cpu1 4.00, cpu2 12.00 ms; "
          "frames 50-52, ticks 100-102");
}

TEST_CASE("M18-D1: a tick with no Swap is counted as unpresented, not as update or draw") {
    PhaseTimers t(1);
    CpuIdle none;   // a desktop: no idle clocks
    t.on_draw_tick(0, none, 7);
    t.on_draw_tick(9 * kMs, none, 8);   // tick 7 reached no Swap (catch-up or game+0x74)
    t.on_swap_entry(20 * kMs, none);
    t.on_swap_exit(21 * kMs, 4);
    PhaseWindow w;
    REQUIRE(t.take_window(w));
    CHECK(w.unpresented == 1);
    CHECK(w.updates == 0);
    CHECK(w.draws == 1);
    CHECK(host::pacing::format_phase_line(w) ==
          "phases: update 0.00, draw 11.00, swap 1.00 ms a tick; draw-phase idle not on this platform; frames 4-4, "
          "ticks 7-8; unpresented ticks 1 (9.00 ms each)");
}

TEST_CASE("M18-D1: each window starts afresh and keeps its own first frame and tick") {
    PhaseTimers t(2);
    CpuIdle none;
    uint64_t now = 0;
    for (uint32_t i = 0; i < 4; ++i) {
        t.on_draw_tick(now, none, 200 + i);
        t.on_swap_entry(now + 10 * kMs, none);
        t.on_swap_exit(now + 11 * kMs, 1 + i);
        now += 16 * kMs;
    }
    PhaseWindow w;
    REQUIRE(t.take_window(w));   // only the newest finished window is kept
    CHECK(w.first_frame == 3);
    CHECK(w.last_frame == 4);
    CHECK(w.first_tick == 202);
    CHECK(w.last_tick == 203);
    CHECK(w.updates == 2);
    CHECK(w.draws == 2);
}

TEST_CASE("M18-D1: a Swap with no hook before it has no draw phase") {
    PhaseTimers t(1);
    CpuIdle none;
    t.on_swap_entry(5 * kMs, none);   // pacing modes 1 and 2 never reach the hook
    t.on_swap_exit(6 * kMs, 1);
    PhaseWindow w;
    REQUIRE(t.take_window(w));
    CHECK(w.draws == 0);
    CHECK(w.swaps == 1);
}
