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
