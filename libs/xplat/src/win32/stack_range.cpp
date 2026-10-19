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
    // VirtualQuery's region runs from the page of the address it was given up to the first page whose state or
    // protection differs. On the OS's own stack that is the stack's top, the TEB's StackBase.
    const uintptr_t region_high = reinterpret_cast<uintptr_t>(info.BaseAddress) + info.RegionSize;
    if (region_high != range_high) {
        // Not the OS's own stack: the TEB's StackBase is the top of a block inside another allocation, xkrnl's stack
        // block on the hybrid host in deterministic mode (libs/xkrnl/src/stack_switch.h, spec M4b-D13), which lies in
        // the arena, one allocation with the XBE image, so its allocation base would name the image and cover every
        // block below this one (spec M18-D4.1's entry check). There the host stack ends at the no-access guard above
        // it, the end of this frame's region, and starts at the TEB's StackLimit, which the stack switch sets to the
        // host stack's bottom (enter_block_teb) and which no guard page moves, because the block has none.
        const auto* tib = reinterpret_cast<const NT_TIB*>(NtCurrentTeb());
        const auto host_low = reinterpret_cast<uintptr_t>(tib->StackLimit);
        const auto here = reinterpret_cast<uintptr_t>(&info);
        if (info.State != MEM_COMMIT || host_low > here || here >= region_high) return 0;
        *low = host_low;
        *high = region_high;
        return 1;
    }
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
