#pragma once
// Keeps Windows' timer resolution at 1 ms for the life of the object, so the timing tests measure the vblank source and
// not the system timer tick.
//
// Why it is needed: the unit-test binary creates hidden windows and GPU devices (the window and render tests), and
// Windows 11 then treats the process as a background one and ignores its timeBeginPeriod requests, so every timed wait
// wakes on the 15.6 ms tick. A wake 5-10 ms late breaks the tests' latency margins (the vblank tests passed alone and
// failed in the full run). Opting out of that throttling (PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION) and
// requesting 1 ms restores the resolution the real host has while its window is on screen.
//
// Declared by hand instead of including <windows.h>: the kernel headers these tests include must never share a
// translation unit with it (AGENTS.md, kernel rules).
#ifdef _WIN32
#include <cstdint>

extern "C" unsigned int __stdcall timeBeginPeriod(unsigned int period_ms);
extern "C" unsigned int __stdcall timeEndPeriod(unsigned int period_ms);
extern "C" int __stdcall SetProcessInformation(void* process, int information_class, void* information,
                                                unsigned long size);
#pragma comment(lib, "winmm.lib")

struct TimerResolution1ms {
    TimerResolution1ms() {
        // PROCESS_POWER_THROTTLING_STATE { Version = 1, ControlMask = IGNORE_TIMER_RESOLUTION (4), StateMask = 0 }:
        // "do not throttle the timer resolution". ProcessPowerThrottling is information class 4. The pseudo handle
        // for the current process is (HANDLE)-1.
        struct {
            unsigned long version;
            unsigned long control_mask;
            unsigned long state_mask;
        } state = {1, 4, 0};
        SetProcessInformation(reinterpret_cast<void*>(~uintptr_t(0)), 4, &state, sizeof state);
        timeBeginPeriod(1);
    }
    ~TimerResolution1ms() { timeEndPeriod(1); }
    TimerResolution1ms(const TimerResolution1ms&) = delete;
    TimerResolution1ms& operator=(const TimerResolution1ms&) = delete;
};
#else
struct TimerResolution1ms {};
#endif
