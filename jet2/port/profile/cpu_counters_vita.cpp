// The event counters of cpu_counters.h on the Vita, through libperf. Each thread selects, starts and reads its own.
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

struct Thread {
    const char * name;
    bool started, failed;
    CounterTotals totals;
};
Thread s_threads[] = {{"game", false, false, {}}, {"device", false, false, {}}, {"render", false, false, {}}};

// The set asked for, with libperf loaded; null when none was or when it did not load.
const CounterSet * load() {
    const char * wanted = getenv("JET2_CPU_COUNTERS");
    const CounterSet * set = jet2::profile::counter_set(wanted ? atoi(wanted) : 0);
    if (!set) return nullptr;
    const int result = sceSysmoduleLoadModule(SCE_SYSMODULE_PERF);
    if (result < 0) HostLog("cpu counters: sceSysmoduleLoadModule: 0x%08X", result);
    return result < 0 ? nullptr : set;
}

bool start(const CounterSet & set, const char * name) {
    int result = scePerfArmPmonReset(SCE_PERF_ARM_PMON_THREAD_ID_SELF);
    for (SceUInt32 i = 0; i < kCounterEvents && result >= 0; i++)
        result = scePerfArmPmonSelectEvent(SCE_PERF_ARM_PMON_THREAD_ID_SELF, i, set[i].code);
    if (result >= 0) result = scePerfArmPmonStart(SCE_PERF_ARM_PMON_THREAD_ID_SELF);
    if (result < 0) HostLog("cpu counters %s: libperf: 0x%08X", name, result);
    return result >= 0;
}

bool read(CounterValues & values) {
    int result = scePerfArmPmonGetCounterValue(SCE_PERF_ARM_PMON_THREAD_ID_SELF, kCycleCounter, &values.cycles);
    for (SceUInt32 i = 0; i < kCounterEvents && result >= 0; i++)
        result = scePerfArmPmonGetCounterValue(SCE_PERF_ARM_PMON_THREAD_ID_SELF, i, &values.events[i]);
    return result >= 0;
}

}  // namespace

void jet2_cpu_counters_frame(int thread) {
    static const CounterSet * const set = load();   // the first of the threads loads the module; the others wait for it
    if (!set) return;
    Thread & self = s_threads[thread];
    if (self.failed) return;
    if (!self.started) {
        self.started = true;
        self.failed = !start(*set, self.name);
        return;
    }
    CounterValues now;
    char line[320];
    if (!read(now)) return;
    if (self.totals.frame(*set, now, sceKernelGetProcessTimeWide(), self.name, line, sizeof line))
        HostLog("%s", line);
}
