#pragma once
// Spec M18-D5: where the kernel's host threads run. The host gives the kernel a placement policy before the guest starts;
// every host thread the kernel then creates is placed by its role, and a guest thread's priority changes
// (KeSetBasePriorityThread on itself, or a priority set before the thread started) ask the policy for its role at the
// new Xbox increment. The kernel keeps each thread's Xbox increment for the guest (KeQueryBasePriorityThread), so only
// the host's priority changes. Without a policy the kernel creates threads as before M18: at the creator's priority
// on every CPU, with the increments mapped onto xplat's four levels.
#include <xplat/xplat.h>

#include <cstdint>

namespace xkrnl {

enum class HostThreadRole {
    Game,    // the guest thread whose start routine is the game's (set_placement_policy)
    Guest,   // every other guest thread, the XBE entry thread among them
    Dpc,     // the timer/DPC thread (vblank callback, xdsound's mix clock)
    Tick,    // the 1 kHz KeTickCount thread
    Draw,    // jsrf-native's overlapped draw thread (spec M19-D2): the start routine set_draw_start_routine names
};

// The placement of a thread of `role` at the Xbox base-priority increment `increment` (XDK THREAD_PRIORITY_*: IDLE -15,
// LOWEST -2, BELOW_NORMAL -1, NORMAL 0, ABOVE_NORMAL 1, HIGHEST 2, TIME_CRITICAL 15). Called on any thread.
using PlacementPolicy = xplat_placement (*)(HostThreadRole role, int32_t increment);
// Set before the guest starts (both boots; tests set and clear it around a kernel). `game_start_routine` is the start
// routine (PsCreateSystemThreadEx's StartRoutine) of the thread that runs the game's main loop: 0x00147FB4 for JSRF
// (M18 profile §5), the host's knowledge, as host_common/pacing/draw_tick.h's addresses are. Null: no policy.
void set_placement_policy(PlacementPolicy policy, uint32_t game_start_routine);
// Spec M19-D2: the start routine (a host routine's id, xkrnl::host_routine) of the thread that runs the overlapped draw,
// placed as HostThreadRole::Draw. 0, the default: none. Set before that thread is created.
void set_draw_start_routine(uint32_t start_routine);

}  // namespace xkrnl
