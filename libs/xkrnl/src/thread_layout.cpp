// The kernel's host thread placement (spec M18-D5; xkrnl/thread_layout.h, host_threads.h).
#include <atomic>

#include "host_threads.h"

namespace xkrnl {
namespace {

// Read by every thread that creates or re-prioritises a host thread; set before the guest starts.
std::atomic<PlacementPolicy> g_policy{nullptr};
std::atomic<uint32_t> g_game_start_routine{0};
std::atomic<uint32_t> g_draw_start_routine{0};

}  // namespace

void set_placement_policy(PlacementPolicy policy, uint32_t game_start_routine) {
    g_game_start_routine.store(game_start_routine, std::memory_order_relaxed);
    g_policy.store(policy, std::memory_order_release);
}

void set_draw_start_routine(uint32_t start_routine) {
    g_draw_start_routine.store(start_routine, std::memory_order_relaxed);
}

namespace detail {

// Xbox base-priority increments (XDK THREAD_PRIORITY_*: IDLE -15, LOWEST -2, BELOW_NORMAL -1, NORMAL 0,
// ABOVE_NORMAL 1, HIGHEST 2, TIME_CRITICAL 15) mapped onto the host's four levels.
xplat_priority host_priority(LONG increment) {
    if (increment >= 15) return XPLAT_PRIORITY_TIME_CRITICAL;
    if (increment >= 2) return XPLAT_PRIORITY_HIGH;
    if (increment <= -2) return XPLAT_PRIORITY_LOW;
    return XPLAT_PRIORITY_NORMAL;
}

bool has_placement_policy() {
    return g_policy.load(std::memory_order_acquire) != nullptr;
}

HostThreadRole role_of_start(PKSTART_ROUTINE start_routine) {
    const uint32_t game = g_game_start_routine.load(std::memory_order_relaxed);
    const uint32_t draw = g_draw_start_routine.load(std::memory_order_relaxed);
    if (game != 0 && uint32_t(start_routine) == game) return HostThreadRole::Game;
    if (draw != 0 && uint32_t(start_routine) == draw) return HostThreadRole::Draw;
    return HostThreadRole::Guest;
}

xplat_thread* create_host_thread(xplat_thread_fn fn, void* arg, size_t stack_bytes, const char* name,
                                 HostThreadRole role, LONG increment) {
    const PlacementPolicy policy = g_policy.load(std::memory_order_acquire);
    if (!policy) return xplat_thread_create(fn, arg, stack_bytes, name);
    return xplat_thread_create_placed(fn, arg, stack_bytes, name, policy(role, int32_t(increment)));
}

int set_own_host_priority(HostThreadRole role, LONG increment) {
    const PlacementPolicy policy = g_policy.load(std::memory_order_acquire);
    if (!policy) return xplat_thread_set_priority(host_priority(increment));
    return xplat_thread_set_own_placement(policy(role, int32_t(increment)));
}

}  // namespace detail
}  // namespace xkrnl
