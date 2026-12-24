// The event counters of cpu_counters.h on the Vita, through libperf. The first of the threads starts them for the whole
// process; each thread reads its own. Only the device thread's have counted on the devkit, both this way and with each
// thread starting its own.
#include <stdlib.h>

#include <psp2/kernel/processmgr.h>
#include <psp2/perf.h>
#include <psp2/sysmodule.h>

#include "cpu_counters.h"
#include "host.h"

namespace {

using jet2::profile::CounterSet;
using jet2::profile::CounterTotals;
using jet2::profile::CounterValues;
using jet2::profile::kCounterEvents;

constexpr SceUInt32 kCycleCounter = 31;   // Developer Tools guide line 474
constexpr SceUID kEveryThread = 0x00010027;   // the SDK's SCE_PERF_ARM_PMON_THREAD_ID_ALL, which VitaSDK does not name

struct Thread {
    const char * name;
    CounterTotals totals;
};
Thread s_threads[] = {{"game", {}}, {"device", {}}, {"render", {}}};

// The set asked for, loaded and counting; null when none was asked for or when libperf refused.
const CounterSet * start() {
    const char * wanted = getenv("JET2_CPU_COUNTERS");
    const CounterSet * set = jet2::profile::counter_set(wanted ? atoi(wanted) : 0);
    if (!set) return nullptr;
    int result = sceSysmoduleLoadModule(SCE_SYSMODULE_PERF);
    if (result >= 0) result = scePerfArmPmonReset(kEveryThread);
    for (SceUInt32 i = 0; i < kCounterEvents && result >= 0; i++)
        result = scePerfArmPmonSelectEvent(kEveryThread, i, (*set)[i].code);
    if (result >= 0) result = scePerfArmPmonStart(kEveryThread);
    if (result < 0) HostLog("cpu counters: libperf: 0x%08X", result);
    return result < 0 ? nullptr : set;
}

bool read(CounterValues & values) {
    int result = scePerfArmPmonGetCounterValue(SCE_PERF_ARM_PMON_THREAD_ID_SELF, kCycleCounter, &values.cycles);
    for (SceUInt32 i = 0; i < kCounterEvents && result >= 0; i++)
        result = scePerfArmPmonGetCounterValue(SCE_PERF_ARM_PMON_THREAD_ID_SELF, i, &values.events[i]);
    return result >= 0;
}

}  // namespace

void jet2_cpu_counters_frame(int thread) {
    static const CounterSet * const set = start();   // the first of the threads does it; the others wait for it
    if (!set) return;
    Thread & self = s_threads[thread];
    CounterValues now;
    char line[320];
    if (!read(now)) return;
    if (self.totals.frame(*set, now, sceKernelGetProcessTimeWide(), self.name, line, sizeof line))
        HostLog("%s", line);
}
