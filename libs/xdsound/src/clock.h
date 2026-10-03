#pragma once
// The clock silent buffers keep time with: kernel interrupt time in 100 ns ticks, replaceable by tests.
#include <cstdint>

namespace xdsound::detail {
using Clock = uint64_t (*)();
void set_clock(Clock clock);   // nullptr restores KeQueryInterruptTime
uint64_t now();
}  // namespace xdsound::detail
