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

// How far from now a timeout is, in 100 ns units, for the two places that take Xbox timeouts (KeWaitForSingleObject
// and friends, KeSetTimer): negative is relative, positive is an absolute system time, and 0 is "now". An absolute time
// that has already passed is 0.
//
// The magnitude is unsigned because -timeout overflows a signed value for INT64_MIN, which is exactly what XAPI's
// SleepEx builds for INFINITE (0x8000000000000000, at 0x00145C43). The result is at most 2^63. Callers add it to
// their own clock and must keep that sum from wrapping.
inline uint64_t ticks_from_now_100ns(int64_t timeout) {
    if (timeout < 0) return uint64_t(0) - uint64_t(timeout);
    const int64_t remaining = timeout - system_time_100ns();
    return remaining <= 0 ? 0 : uint64_t(remaining);
}

struct KernelState;
// Interrupt time: 100 ns units since the kernel started (KeQueryInterruptTime). Normally from the monotonic clock; in
// deterministic mode the virtual clock's time, read without moving it (spec M4b-D4). KTIMER due times are kept in
// these units.
uint64_t interrupt_time_100ns(const KernelState& k);

// The guest's system time: in deterministic mode the epoch (2001-11-15, spec M4b-D4) plus virtual interrupt time,
// otherwise system_time_100ns().
int64_t system_time_100ns(const KernelState& k);
// ticks_from_now_100ns against system_time_100ns(k), for absolute timeouts in either mode.
uint64_t ticks_from_now_100ns(const KernelState& k, int64_t timeout);
// Deterministic mode only: a guest-visible clock read (KeQueryInterruptTime, QPC), which moves the clock 1 us on.
uint64_t read_virtual_ns(KernelState& k);

}  // namespace xkrnl::detail
