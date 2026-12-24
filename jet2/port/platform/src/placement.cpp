// The placement table (survey section 2.3; renderer design section 5). Scheduler rules from the System Internals
// Guide, "Thread management": fixed priorities 64-191 (lower is higher), no time slicing, priorities 64-127 are
// per-core queues (pin to exactly one core), 128-191 one common queue.
#include <jet2_platform.h>

#include <algorithm>
#include <atomic>

#include "os.h"

namespace jet2 {
namespace {

// SCE_KERNEL_CPU_MASK_USER_0..2 and _SYSTEM (psp2/kernel/cpu.h); the system core needs CapUnlocker.
constexpr unsigned kCpu0 = 0x00010000;
constexpr unsigned kCpu1 = 0x00020000;
constexpr unsigned kCpu2 = 0x00040000;
constexpr unsigned kCpu3 = 0x00080000;
// Threads with no core of their own: never CPU0, which is the game thread's. Loading, decoding and the log would
// otherwise take its time whenever it waits, and leave its cache cold.
constexpr unsigned kOffGameCpu = kCpu1 | kCpu2;

constexpr size_t kKiB = 1024;

// Priorities are those at Win32 priority 0; ADX's own values (lock 15, safe 2, vsync 1, idle -15) then give
// vsync 80 and 81, idle 100, safe 101.
constexpr Placement kRoles[] = {
    /* Game         */ {"game", kCpu0, 96, 512 * kKiB, true},
    /* Render       */ {"render", kCpu1, 96, 256 * kKiB, true},
    // as large a stack as the main thread's (sceUserMainThreadStackSize, host/platform_main.cpp), on which Jet2's
    // device layer ran before it had a thread of its own
    /* Device       */ {"device", kCpu1, 96, 2048 * kKiB, true},
    /* DisplayQueue */ {"display queue", kCpu2, 64, 64 * kKiB, true},
    /* Mixer        */ {"mixer", kCpu3, 72, 128 * kKiB, true},
    // above the mixer: they share a core, there is no time slicing, and the mixer can be busy without a pause (its
    // effects emulation was about half the samples of a title capture, 2026-12-22)
    /* VBlank       */ {"vblank", kCpu3, 70, 256 * kKiB, true},
    /* AdxVsync0    */ {"adx vsync", kCpu2, 81, 256 * kKiB, false},
    /* AdxVsync1    */ {"adx vsync 2", kCpu2, 82, 256 * kKiB, false},
    /* AdxSafe      */ {"adx safe", kCpu2, 103, 64 * kKiB, false},
    /* AdxIdle      */ {"adx idle", kCpu2, 85, 256 * kKiB, false},
    /* Watchdog     */ {"watchdog", kCpu2, 90, 128 * kKiB, true},
    /* FileStream   */ {"file stream", kCpu2, 112, 128 * kKiB, false},
    /* IoWorker     */ {"file io", kCpu2, 112, 64 * kKiB, true},
    /* Worker       */ {"worker", kCpu2, 140, 256 * kKiB, false},
    /* Graffiti     */ {"graffiti", kOffGameCpu, 180, 256 * kKiB, false},
    /* LogWriter    */ {"log writer", kOffGameCpu, 185, 64 * kKiB, true},
    // The renderer's scans (gxm/scans.h): below every thread with a deadline. It works at a cut to a new scene, when
    // the game thread waits for the device thread, so it may take core 0, and the fourth core; it sleeps otherwise.
    // In the common queue, so that it may name more than one core and the scheduler moves it to the idle one.
    /* Scan         */ {"scan", kCpu0 | kCpu3, 170, 128 * kKiB, true},
    // The renderer's recording of the device thread's calls, the draws' decisions with them (gxm/backend.h), from a
    // ring of its own (gxm/packets.h). Every frame waits for it, so it may not depend on the fourth core alone, where
    // the most time is left: that is the system's own, whose threads run above ours and took nine tenths of it for 35 s
    // of a run (JET2_CORE_LOAD, 2026-12-24: one to six frames a second with this thread pinned there). In the common queue the
    // scheduler moves it to a core that is free, the device thread's among them while that waits for it. First of that
    // queue, and below every thread that has a core of its own. Only with the fourth core (render_platform_vita.cpp).
    /* Encode       */ {"encode", kCpu1 | kCpu2 | kCpu3, 128, 64 * kKiB, true},
    // The stage's sorted list (game/stage_list.h): a job a camera a frame that the game thread waits for, on the
    // renderer's core with the device thread on. Above the renderer, so the job does not wait for it, and below CRI
    // and the display queue, which run for moments.
    /* StageList    */ {"stage list", kCpu2, 92, 64 * kKiB, true},
    /* Unknown      */ {"thread", kOffGameCpu, 160, 256 * kKiB, false},
};
static_assert(sizeof kRoles / sizeof kRoles[0] == (size_t)Role::Count);

// The cores when the Direct3D device thread is on (spec M30-D11), which takes core 1: the renderer moves to core 2.
// Names, priorities and stacks are kRoles'. Only with the fourth core.
//
// CRI's and the file threads share core 2 with the renderer, which leaves about 70% of it free, and not core 3 with
// the mixer: the mixer can need more than its whole core for seconds in a crowd, nothing below it on that core runs
// then, and the music's buffer holds 0.37 s. CRI is above the renderer and the file threads are below it.
constexpr unsigned kCpu23 = kCpu2 | kCpu3;
constexpr unsigned kDeviceThreadCores[] = {
    /* Game         */ kCpu0,
    /* Render       */ kCpu2,
    /* Device       */ kCpu1,
    /* DisplayQueue */ kCpu2,
    /* Mixer        */ kCpu3,
    /* VBlank       */ kCpu3,
    /* AdxVsync0    */ kCpu2,
    /* AdxVsync1    */ kCpu2,
    /* AdxSafe      */ kCpu2,
    /* AdxIdle      */ kCpu2,
    /* Watchdog     */ kCpu3,
    /* FileStream   */ kCpu2,
    /* IoWorker     */ kCpu2,
    /* Worker       */ kCpu23,
    /* Graffiti     */ kOffGameCpu,
    /* LogWriter    */ kOffGameCpu,
    /* Scan         */ kCpu0 | kCpu3,
    /* Encode       */ kCpu1 | kCpu2 | kCpu3,
    /* StageList    */ kCpu2,
    /* Unknown      */ kOffGameCpu,
};
static_assert(sizeof kDeviceThreadCores / sizeof kDeviceThreadCores[0] == (size_t)Role::Count);

std::atomic<bool> s_device_thread{false};   // set once, before the threads it moves

}  // namespace

void set_device_thread(bool on) { s_device_thread.store(on, std::memory_order_relaxed); }

Placement placement_for(Role role, bool cpu3) {
    Placement placement = kRoles[(size_t)role];
    if (cpu3 && s_device_thread.load(std::memory_order_relaxed)) placement.cpu_mask = kDeviceThreadCores[(size_t)role];
    // Without CapUnlocker the fourth core's threads share core 2, keeping their priorities, so mixer and vblank still
    // preempt audio decoding and file work there.
    if (!cpu3 && (placement.cpu_mask & kCpu3) != 0) placement.cpu_mask = (placement.cpu_mask & ~kCpu3) | kCpu2;
    return placement;
}

int vita_priority(const Placement& placement, int windows_priority) {
    if (placement.fixed_priority) return placement.priority;
    const bool individual = placement.priority < 128;
    const int low = individual ? 64 : 128;
    const int high = individual ? 127 : 191;
    return std::clamp(placement.priority - windows_priority, low, high);
}

bool cpu3_usable() {
    static const bool usable = os::cpu_usable(3);
    return usable;
}

}  // namespace jet2
