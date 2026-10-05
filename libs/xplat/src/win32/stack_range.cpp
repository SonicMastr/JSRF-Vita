// Why this is per-OS: SDL3 has no API for a thread's stack bounds. The lockstep hash (spec M4b-D12) replaces pointers
// into guest thread stacks with their depth below the stack top, because the OS places each stack differently on every
// run. GetCurrentThreadStackLimits (Windows 8 and later) returns the reserved range of the calling thread.
#include <windows.h>

#include "xplat/xplat.h"

extern "C" int xplat_thread_stack_range(uint32_t* low, uint32_t* high) {
    ULONG_PTR range_low = 0;
    ULONG_PTR range_high = 0;
    GetCurrentThreadStackLimits(&range_low, &range_high);
    if (range_low >= range_high || range_high > 0xFFFFFFFFull) return 0;   // a 64-bit process: does not fit
    *low = uint32_t(range_low);
    *high = uint32_t(range_high);
    return 1;
}
