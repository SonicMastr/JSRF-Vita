#include "virtual_clock.h"

namespace xkrnl::detail {

VirtualClock::VirtualClock(volatile uint32_t* tick_count) : tick_count_(tick_count) {
    publish_tick_count(0);
}

uint64_t VirtualClock::read_ns() {
    // One atomic step: the time returned is the time this read moved on from, even if another thread steps too.
    const uint64_t now = now_.fetch_add(kReadStepNs);
    publish_tick_count(now + kReadStepNs);
    return now;
}

void VirtualClock::advance_to(uint64_t ns) {
    uint64_t current = now_.load();
    while (ns > current) {   // an earlier value is ignored: the clock never goes back
        if (now_.compare_exchange_weak(current, ns)) {
            publish_tick_count(ns);
            return;
        }
    }
}

void VirtualClock::advance_by(uint64_t ns) {
    publish_tick_count(now_.fetch_add(ns) + ns);
}

void VirtualClock::publish_tick_count(uint64_t ns) {
    // KeTickCount is milliseconds since boot; an aligned 32-bit store is atomic on x86, as in TickCounter::run.
    if (tick_count_) *tick_count_ = uint32_t(ns / 1'000'000);
}

}  // namespace xkrnl::detail
