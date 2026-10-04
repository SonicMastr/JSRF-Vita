// Precise timers on Windows (xplat.h: xplat_request_precise_timers).
//
// Every timed wait in the kernel ends in SDL_WaitConditionTimeout, which sleeps on the system timer tick. SDL3 asks
// for a 1 ms tick (timeBeginPeriod(1) in SDL_InitTicks), but Windows 11 ignores that request for a process whose
// windows are hidden, minimised or occluded and wakes its timers on the 15.6 ms tick instead (seen with --hidden-window
// and in the unit-test binary after the window tests: waits 5 to 14 ms late). Opting out with
// PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION keeps the request honoured. timeBeginPeriod(1) is repeated here so
// the resolution does not depend on SDL having started its timers yet (SDL's own request and ours are counted
// separately by Windows, which is harmless). Notes: docs/superpowers/notes/2026-10-02-m3a-surface.md, "Timer resolution".
#include <windows.h>

#include <timeapi.h>

#include <mutex>

#include "xplat/xplat.h"

// The Windows SDK declares this flag from 10.0.22621 (Windows 11 22H2); older SDKs, which this still has to build with,
// do not. The value is the documented one (PROCESS_POWER_THROTTLING_STATE.ControlMask bit 2).
#ifndef PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION
#define PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION 0x4
#endif

extern "C" void xplat_request_precise_timers(void) {
    // Once per process: each timeBeginPeriod must be matched by a timeEndPeriod, and this one lasts for the process.
    static std::once_flag once;
    std::call_once(once, [] {
        PROCESS_POWER_THROTTLING_STATE state = {};
        state.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
        state.ControlMask = PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION;
        state.StateMask = 0;   // a ControlMask bit with its StateMask bit clear: do NOT throttle the timer resolution
        // Fails on Windows before 11 / 10 2004 (information class unknown); there the throttling does not exist.
        SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &state, sizeof state);
        timeBeginPeriod(1);
    });
}
