// Why this is per-OS: SDL3 has no call for a thread's stack. The Vita's kernel describes each thread, its stack among
// it (vitasdk psp2common/kernel/threadmgr.h, SceKernelThreadInfo::stack and stackSize). Addresses are 32-bit here.
#include <psp2/kernel/threadmgr.h>

#include "xplat/xplat.h"

extern "C" int xplat_thread_stack_range(uint32_t* low, uint32_t* high) {
    SceKernelThreadInfo info{};
    info.size = sizeof info;   // the kernel checks the caller's idea of the structure's size
    if (sceKernelGetThreadInfo(sceKernelGetThreadId(), &info) < 0 || info.stackSize <= 0) return 0;
    *low = uint32_t(reinterpret_cast<uintptr_t>(info.stack));
    *high = *low + uint32_t(info.stackSize);
    return 1;
}

extern "C" int xplat_thread_host_stack_range(uintptr_t* low, uintptr_t* high) {
    if (!low || !high) return 0;
    uint32_t range_low = 0, range_high = 0;
    if (!xplat_thread_stack_range(&range_low, &range_high)) return 0;
    *low = range_low;
    *high = range_high;
    return 1;
}

// Vita stacks are backed whole: their reserved size does not measure the deepest call chain (M15-D5).
extern "C" int xplat_stack_committed_bytes(uintptr_t, uintptr_t, size_t*) { return 0; }
