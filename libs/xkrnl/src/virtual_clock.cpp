#include "virtual_clock.h"

namespace xkrnl::detail {

VirtualClock::VirtualClock(volatile uint32_t* tick_count) : tick_count_(tick_count) {
    store(0);
}

uint64_t VirtualClock::read_ns() {
    const uint64_t now = now_.load();
    store(now + kReadStepNs);
    return now;
}

void VirtualClock::advance_to(uint64_t ns) {
    if (ns > now_.load()) store(ns);
}

void VirtualClock::advance_by(uint64_t ns) {
    store(now_.load() + ns);
}

void VirtualClock::store(uint64_t ns) {
    now_.store(ns);
    // KeTickCount is milliseconds since boot; an aligned 32-bit store is atomic on x86, as in TickCounter::run.
    if (tick_count_) *tick_count_ = uint32_t(ns / 1'000'000);
}

}  // namespace xkrnl::detail
