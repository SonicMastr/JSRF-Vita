// Logic catch-up for the game built from source (spec M16-D12, --catch-up <n>): the game steps its logic once per
// shown frame, so at 30 frames a second it would run at half speed. The main loop (CActMan::IdleSub, 0x00013A80) asks
// here once per tick, after the update and before anything is drawn, at the place of its only RDTSC, where the
// recompiled build's draw-tick hook sits (host_common/pacing/draw_tick.h). When the policy says the game is behind,
// the loop sets its own "no scene draw, no Present this tick" flag (m_bSkipDraw, game+0x74) and the next update runs
// at once.
#include "host.h"

#include <atomic>
#include <cstdint>

#include <xplat/xplat.h>

#include "pacing/catch_up.h"

namespace jet2::host {
namespace {

::host::pacing::CatchUpPolicy g_policy{1};
uint32_t g_most_ticks_per_frame = 1;
std::atomic<uint64_t> g_ticks{0};   // read by the render thread's frame line

}  // namespace

void set_catch_up(uint32_t most_ticks_per_frame) {
    g_most_ticks_per_frame = most_ticks_per_frame ? most_ticks_per_frame : 1;
    g_policy = ::host::pacing::CatchUpPolicy(g_most_ticks_per_frame);
}

uint64_t game_tick_count() { return g_ticks.load(std::memory_order_relaxed); }

}  // namespace jet2::host

// Called by the game thread only. `game_leaves_unpresented` is the game's own flag for this tick; the result is
// whether to set it.
extern "C" int jet2_catch_up_tick(int game_leaves_unpresented) {
    using namespace jet2::host;
    g_ticks.fetch_add(1, std::memory_order_relaxed);
    if (g_most_ticks_per_frame <= 1) return 0;
    return g_policy.should_skip_present(xplat_monotonic_ns(), game_leaves_unpresented != 0) ? 1 : 0;
}
