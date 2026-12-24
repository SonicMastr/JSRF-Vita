// What each busy thread's cycles went to, from the Cortex-A9's own event counters (env JET2_CPU_COUNTERS=1 or 2): one
// line a second for the game thread, the Direct3D device thread and the render thread. On the devkit only the device
// thread's counters have moved so far; the other two lines say 0 (2026-12-23, cause unknown). A sampling profile says
// where the time is spent; this says why: "waiting for code" are the cycles the instruction cache kept the core waiting, "waiting
// for data" those of the data cache. Two builds with the same functions can differ in these alone, by where the linker
// put the code and the data.
//
// libperf keeps six event counters and a cycle counter a thread, saved and restored with it (Developer Tools guide lines
// 474 to 498), so another thread on the same core is not in them. Six at a time: 1 is the caches' set, 2 the set of the
// address translation, the writes, the barriers and the lines that another core held. It is a development library: the
// module is loaded only when the line is asked for.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace jet2::profile {

constexpr int kCounterEvents = 6;

// What one counter counts: the Cortex-A9's code for it, its words in the line, and whether it counts cycles (written as
// a share of the thread's cycles) or happenings (written as thousands a frame).
struct CounterEvent {
    uint8_t code;
    const char * name;
    bool cycles;
};
using CounterSet = CounterEvent[kCounterEvents];

// The set of JET2_CPU_COUNTERS=1 or 2; null for anything else.
const CounterSet * counter_set(int number);

// One reading of a thread's counters, each of which wraps at 32 bits (the cycles in 9.7 s at 444 MHz).
struct CounterValues {
    uint32_t cycles = 0;
    uint32_t events[kCounterEvents] = {};
};

// One thread's counts since its last line.
class CounterTotals {
public:
    // A frame of the thread has ended. True when a second has gone by: line then holds the averages a frame.
    bool frame(const CounterSet & set, const CounterValues & now, uint64_t now_us, const char * thread, char * line,
               size_t size);

private:
    bool began_ = false;
    CounterValues last_;
    uint64_t since_ = 0, cycles_ = 0, events_[kCounterEvents] = {};
    uint32_t frames_ = 0;
};

}  // namespace jet2::profile

#ifdef __cplusplus
extern "C" {
#endif
#define JET2_COUNTERS_GAME 0
#define JET2_COUNTERS_DEVICE 1
#define JET2_COUNTERS_RENDER 2
// The calling thread, one of the three above, has ended a frame (cpu_counters_vita.cpp). Without JET2_CPU_COUNTERS it
// does nothing.
void jet2_cpu_counters_frame(int thread);
#ifdef __cplusplus
}
#endif
