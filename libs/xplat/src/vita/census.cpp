// The thread census's statistics on the PS Vita (spec M18-D1; M17's Task F0 design,
// docs/superpowers/notes/2026-10-17-m17-frame-prep-design.md:647-699). SDL3 has no API for them, hence this file.
//
// sceKernelGetThreadInfo and sceKernelGetSystemInfo are SceLibKernel's (VitaSDK psp2/kernel/threadmgr/thread.h;
// NIDs 0x8D9C5461 and 0xE0241FAA in vita-headers db/360/SceLibKernel.yml). Both take a structure whose `size` field
// the caller sets first. SceKernelSysClock values are microseconds.
#include <psp2/kernel/threadmgr.h>

#include <algorithm>
#include <cstring>

#include "xplat/xplat.h"

extern "C" int xplat_thread_stats_of(uint64_t id, xplat_thread_stats* out) {
    SceKernelThreadInfo info;
    std::memset(&info, 0, sizeof info);
    info.size = sizeof info;
    if (sceKernelGetThreadInfo(SceUID(id), &info) < 0) return 0;   // deleted (joined) or never a thread
    out->run_us = uint64_t(info.runClocks);
    out->last_cpu = info.lastExecutedCpuId;
    out->cpu_changes = info.changeCpuCount;
    out->priority = info.currentPriority;
    out->affinity = uint32_t(info.currentCpuAffinityMask);
    return 1;
}

extern "C" int xplat_read_cpu_stats(xplat_cpu_stats* out, int max) {
    SceKernelSystemInfo info;
    std::memset(&info, 0, sizeof info);
    info.size = sizeof info;   // 0x48 (VITASDK_BUILD_ASSERT_EQ in thread.h)
    if (sceKernelGetSystemInfo(&info) < 0) return 0;
    // cpuInfo has four entries: the application's CPUs 0-2 and the system's CPU 3.
    const int count = std::min(max, 4);
    for (int i = 0; i < count; ++i) {
        out[i].idle_us = uint64_t(info.cpuInfo[i].idleClock);
        out[i].switches = info.cpuInfo[i].threadSwitchCount;
    }
    return count;
}
