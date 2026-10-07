#pragma once
// QueryPerformanceCounter replacement (spec M3a-D6). XAPI's own function (0x00145560) is raw RDTSC: on the Xbox's
// 733 MHz Pentium III the time-stamp counter ticks at exactly the rate QueryPerformanceFrequency reports, but run
// natively on a modern CPU it ticks 3-5 times faster, and the game's clock would run that much too fast.
// QueryPerformanceFrequency (0x00145571) returns the constant 0x2BB5C755 = 733,333,333 and stays native.
#include <cstdint>
#include <vector>

#include <xkrnl/callconv.h>
#include <xkrnl/xdk_replacement.h>
#include <xmem/guest.h>

namespace xapi {

// The counter rate the game assumes: QueryPerformanceFrequency's constant (0x00145571, `MOV EAX,0x2BB5C755` path).
constexpr uint64_t kXboxPerformanceFrequency = 733'333'333;

// Ticks of the 733.33 MHz counter in `ns` nanoseconds, rounded down. Exact for every uint64_t input: the
// multiplication is split at whole seconds so it cannot overflow.
uint64_t performance_ticks_from_ns(uint64_t ns);

// BOOL WINAPI QueryPerformanceCounter(LARGE_INTEGER* lpPerformanceCount). 0x00145560 starts `MOV ECX,[ESP+4];
// RDTSC` (xdk.csv bytes 8B4C24040F31) and ends in `RET 4`: stdcall with 1 argument (Ghidra, plan Task 4 Step 1).
// Returns TRUE (1).
int32_t XBOXAPI QueryPerformanceCounter(xmem::GuestPtr<int64_t> count);   // a guest LARGE_INTEGER (spec M14-D3)

const std::vector<xkrnl::XdkReplacement>& time_replacements();

}  // namespace xapi
