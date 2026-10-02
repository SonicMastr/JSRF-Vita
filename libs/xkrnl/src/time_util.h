#pragma once
// Conversions between host time and the Xbox's 100 ns units.
#include <xplat/xplat.h>

#include <cstdint>

namespace xkrnl::detail {

// 100 ns intervals from 1601-01-01 (the Xbox/NT epoch) to 1970-01-01 (xplat's epoch).
constexpr int64_t kUnixEpochIn100ns = 116444736000000000;

// The system time in Xbox units: 100 ns intervals since 1601-01-01 UTC (what KeQuerySystemTime returns).
inline int64_t system_time_100ns() {
    return xplat_utc_ns() / 100 + kUnixEpochIn100ns;
}

struct KernelState;
// Interrupt time: 100 ns units since the kernel started, from the monotonic clock (KeQueryInterruptTime). KTIMER due
// times are kept in these units.
uint64_t interrupt_time_100ns(const KernelState& k);

}  // namespace xkrnl::detail
