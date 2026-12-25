// The cores' report (core_load.h), from the kernel's counts: SceKernelThreadInfo.runClocks, in microseconds
// (kernel/threadmgr.h), and SceKernelSystemInfo.idleClock, whose unit the SDK does not give: read as microseconds
// too, a core's threads and its idle time add up to the interval.
#include "core_load.h"

#include <stdlib.h>

#include <atomic>
#include <cstdint>
#include <cstdio>

#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>

#include "host.h"

namespace jet2::profile {
namespace {

constexpr int kThreads = 48, kCores = 4;
constexpr unsigned kSliceUs = 100 * 1000;   // the worst slice of each second is named beside the sums
constexpr int kSlices = 10;

struct Watched {
    std::atomic<int> id{0};
    const char* name = nullptr;
    uint64_t run = 0;        // at the last slice
    uint32_t second_us = 0;  // of this second
    int core = -1;           // -1: may use several
};

Watched g_threads[kThreads];
std::atomic<int> g_count{0};

struct Core {
    uint64_t idle = 0;       // at the last slice
    uint32_t idle_us = 0, named_us = 0;      // of this slice
    uint32_t idle_second = 0, named_second = 0, worst_other = 0;
};

int only_core(int mask) {
    for (int core = 0; core < kCores; core++)
        if (mask == static_cast<int>(SCE_KERNEL_CPU_MASK_USER_0 << core)) return core;
    return -1;
}

void read_threads(Core* cores) {
    const int count = g_count.load(std::memory_order_acquire);
    for (int i = 0; i < count && i < kThreads; i++) {
        Watched& thread = g_threads[i];
        const int id = thread.id.load(std::memory_order_acquire);
        if (id == 0) continue;
        SceKernelThreadInfo info{};
        info.size = sizeof info;
        if (sceKernelGetThreadInfo(id, &info) < 0) {   // it has ended
            thread.id.store(0, std::memory_order_relaxed);
            continue;
        }
        const uint64_t run = info.runClocks;
        const uint32_t us = thread.run ? static_cast<uint32_t>(run - thread.run) : 0;
        thread.run = run;
        thread.second_us += us;
        thread.core = only_core(info.currentCpuAffinityMask);
        // one that may use several cores counts where it ran last
        const int core = thread.core >= 0 ? thread.core : info.lastExecutedCpuId;
        if (core >= 0 && core < kCores) cores[core].named_us += us;
    }
}

void report(Core* cores, uint32_t second_us) {
    const int count = g_count.load(std::memory_order_acquire);
    for (int c = 0; c < kCores; c++) {
        Core& core = cores[c];
        char line[320];
        const int32_t other = static_cast<int32_t>(second_us - core.idle_second - core.named_second);
        int at = std::snprintf(line, sizeof line, "core %d: %.0f ms: idle %.0f, other %.0f (most %.0f of 100)", c,
                               second_us / 1000.0, core.idle_second / 1000.0, other / 1000.0, core.worst_other / 1000.0);
        for (int i = 0; i < count && i < kThreads && at < static_cast<int>(sizeof line) - 40; i++) {
            Watched& thread = g_threads[i];
            if (thread.second_us < 500 || (thread.core >= 0 ? thread.core != c : c != 0)) continue;
            at += std::snprintf(line + at, sizeof line - at, ", %s%s %.0f", thread.core < 0 ? "any core: " : "",
                                thread.name, thread.second_us / 1000.0);
        }
        HostLog("%s", line);
        core.idle_second = core.named_second = core.worst_other = 0;
    }
    for (int i = 0; i < count && i < kThreads; i++) g_threads[i].second_us = 0;
}

int report_main(SceSize, void*) {
    Core cores[kCores];
    uint64_t last = 0;
    uint32_t second_us = 0;
    for (int slice = 0;; slice++) {
        SceKernelSystemInfo system{};
        system.size = sizeof system;
        const uint64_t now = sceKernelGetProcessTimeWide();
        if (sceKernelGetSystemInfo(&system) < 0) {
            HostLog("cores: sceKernelGetSystemInfo gives nothing");
            return 0;
        }
        for (Core& core : cores) core.named_us = 0;
        read_threads(cores);
        const uint32_t slice_us = last ? static_cast<uint32_t>(now - last) : 0;
        for (int c = 0; c < kCores; c++) {
            Core& core = cores[c];
            const uint64_t idle = system.cpuInfo[c].idleClock;
            core.idle_us = last ? static_cast<uint32_t>(idle - core.idle) : 0;
            core.idle = idle;
            core.idle_second += core.idle_us;
            core.named_second += core.named_us;
            const int32_t other = static_cast<int32_t>(slice_us - core.idle_us - core.named_us);
            if (other > static_cast<int32_t>(core.worst_other)) core.worst_other = static_cast<uint32_t>(other);
        }
        second_us += slice_us;
        last = now;
        if (slice != 0 && slice % kSlices == 0) {
            report(cores, second_us);
            second_us = 0;
        }
        sceKernelDelayThread(kSliceUs);
    }
}

// JET2_CORE_HOG: below the mixer (72), as the system's threads were seen to be, and above every other of ours.
constexpr int kHogPriority = 80;
unsigned g_hog_percent = 0, g_hog_from_s = 0;

int hog_main(SceSize, void*) {
    sceKernelDelayThread(g_hog_from_s * 1000u * 1000u);
    HostLog("cores: the fourth core is taken from here on, %u%% of it (JET2_CORE_HOG)", g_hog_percent);
    constexpr uint32_t kPeriodUs = 100 * 1000;
    const uint32_t busy_us = kPeriodUs / 100 * g_hog_percent;
    for (;;) {
        const uint32_t start = sceKernelGetProcessTimeLow();
        while (sceKernelGetProcessTimeLow() - start < busy_us) {
        }
        sceKernelDelayThread(kPeriodUs - busy_us);
    }
}

void start_hog(const char* wanted) {
    if (!wanted || std::sscanf(wanted, "%u@%u", &g_hog_percent, &g_hog_from_s) < 1) return;
    if (g_hog_percent == 0 || g_hog_percent > 99) return;
    const SceUID thread = sceKernelCreateThread("jet2 core hog", hog_main, kHogPriority, 16u << 10, 0,
                                                static_cast<int>(SCE_KERNEL_CPU_MASK_USER_0 << 3), nullptr);
    if (thread < 0 || sceKernelStartThread(thread, 0, nullptr) < 0) HostLog("cores: the fourth core cannot be taken");
}

}  // namespace

void core_load_thread(int id, const char* name) {
    if (id <= 0) return;
    const int at = g_count.load(std::memory_order_relaxed) < kThreads ? g_count.fetch_add(1, std::memory_order_relaxed)
                                                                      : kThreads;
    if (at >= kThreads) return;
    g_threads[at].name = name;
    g_threads[at].id.store(id, std::memory_order_release);
}

void core_load_start() {
    start_hog(getenv("JET2_CORE_HOG"));
    const char* wanted = getenv("JET2_CORE_LOAD");
    if (!wanted || !atoi(wanted)) return;
    // above everything else on its core, or it would miss what it is for; it runs a few microseconds a slice
    const SceUID thread = sceKernelCreateThread("jet2 core load", report_main, 64, 16u << 10, 0,
                                                SCE_KERNEL_CPU_MASK_USER_2, nullptr);
    if (thread < 0 || sceKernelStartThread(thread, 0, nullptr) < 0) HostLog("cores: no thread for the report");
}

}  // namespace jet2::profile
