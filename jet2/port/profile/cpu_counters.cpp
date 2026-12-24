#include "cpu_counters.h"

#include <stdio.h>

namespace jet2::profile {
namespace {

// The codes are those of the SDK's libperf.h (and VitaSDK's psp2/perf.h).
constexpr CounterSet kCaches = {
    {0x60, "waiting for code", true}, {0x61, "waiting for data", true},   // ICACHE_STALL, DCACHE_STALL
    {0x68, "instructions", false},                                        // INST_RENAME
    {0x01, "code misses", false},     {0x03, "data misses", false},       // ICACHE_MISS, DCACHE_MISS
    {0x10, "mispredicted branches", false},                               // BRANCH_MISPREDICT
};
constexpr CounterSet kMemory = {
    {0x82, "translating code addresses", true}, {0x83, "translating data addresses", true},   // INST_, DATA_MAINTLB_STALL
    {0x81, "waiting to write", true},           {0x86, "in barriers", true},                  // WRITE_STALL, DMB_STALL
    {0x51, "lines from another core", false},   {0x50, "lines from memory", false},   // COHERENT_LF_HIT, _MISS
};

}  // namespace

const CounterSet * counter_set(int number) { return number == 1 ? &kCaches : number == 2 ? &kMemory : nullptr; }

bool CounterTotals::frame(const CounterSet & set, const CounterValues & now, uint64_t now_us, const char * thread,
                          char * line, size_t size) {
    if (!began_) {
        began_ = true;
        last_ = now;
        since_ = now_us;
        return false;
    }
    // the difference of two 32-bit readings is right across one wrap
    cycles_ += static_cast<uint32_t>(now.cycles - last_.cycles);
    for (int i = 0; i < kCounterEvents; i++) events_[i] += static_cast<uint32_t>(now.events[i] - last_.events[i]);
    last_ = now;
    frames_++;
    if (now_us - since_ < 1000000) return false;

    int length = snprintf(line, size, "cpu counters %s: %u frames, a frame: %.2f M cycles", thread,
                          static_cast<unsigned>(frames_), static_cast<double>(cycles_) / frames_ / 1e6);
    for (int i = 0; i < kCounterEvents && length >= 0 && static_cast<size_t>(length) < size; i++) {
        const double count = static_cast<double>(events_[i]);
        const double value = set[i].cycles ? (cycles_ ? 100.0 * count / static_cast<double>(cycles_) : 0.0)
                                           : count / frames_ / 1e3;
        length += snprintf(line + length, size - length, ", %s %.1f%s", set[i].name, value, set[i].cycles ? "%" : " K");
    }
    since_ = now_us;
    cycles_ = 0;
    for (uint64_t & event : events_) event = 0;
    frames_ = 0;
    return true;
}

}  // namespace jet2::profile
