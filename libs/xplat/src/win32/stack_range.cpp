// Why this is per-OS: SDL3 has no API for a thread's stack bounds. The lockstep hash (spec M4b-D12) replaces pointers
// into guest thread stacks with their depth below the stack top, because the OS places each stack differently on every
// run. GetCurrentThreadStackLimits (Windows 8 and later) returns the reserved range of the calling thread.
#include <windows.h>

#include "xplat/xplat.h"

extern "C" int xplat_thread_host_stack_range(uintptr_t* low, uintptr_t* high) {
    if (!low || !high) return 0;
    ULONG_PTR range_low = 0, range_high = 0;
    GetCurrentThreadStackLimits(&range_low, &range_high);
    MEMORY_BASIC_INFORMATION info{};
    // VirtualQuery::AllocationBase includes the uncommitted reservation below the Windows stack limit (M15-D5).
    if (!VirtualQuery(&info, &info, sizeof info)) return 0;
    const auto reserved_low = reinterpret_cast<uintptr_t>(info.AllocationBase);
    if (!reserved_low || reserved_low >= range_high) return 0;
    *low = reserved_low;
    *high = range_high;
    return 1;
}

extern "C" int xplat_stack_committed_bytes(uintptr_t low, uintptr_t high, size_t* bytes) {
    if (!bytes || low >= high) return 0;
    size_t committed = 0;
    for (uintptr_t cursor = low; cursor < high;) {
        MEMORY_BASIC_INFORMATION info{};
        if (!VirtualQuery(reinterpret_cast<const void*>(cursor), &info, sizeof info)) return 0;
        const auto region_low = reinterpret_cast<uintptr_t>(info.BaseAddress);
        if (region_low > cursor || info.RegionSize > UINTPTR_MAX - region_low) return 0;
        const uintptr_t region_end = region_low + info.RegionSize;
        if (region_end <= cursor) return 0;
        const uintptr_t end = region_end < high ? region_end : high;
        // Guard pages are committed backing too; never touch them while measuring (MEMORY_BASIC_INFORMATION).
        if (info.State == MEM_COMMIT) committed += end - cursor;
        cursor = end;
    }
    *bytes = committed;
    return 1;
}

extern "C" int xplat_thread_stack_range(uint32_t* low, uint32_t* high) {
    ULONG_PTR range_low = 0;
    ULONG_PTR range_high = 0;
    GetCurrentThreadStackLimits(&range_low, &range_high);
    if (range_low >= range_high || range_high > 0xFFFFFFFFull) return 0;   // a 64-bit process: does not fit
    *low = uint32_t(range_low);
    *high = uint32_t(range_high);
    return 1;
}
