#include "xapi/time.h"

#include <xkrnl/kernel.h>
#include <xplat/xplat.h>

#include <optional>

namespace xapi {

uint64_t performance_ticks_from_ns(uint64_t ns) {
    constexpr uint64_t kNsPerSecond = 1'000'000'000;
    const uint64_t seconds = ns / kNsPerSecond;
    const uint64_t rest_ns = ns % kNsPerSecond;
    // rest_ns < 1e9 and the frequency < 1e9, so their product is below 1e18 and fits in 64 bits.
    return seconds * kXboxPerformanceFrequency + rest_ns * kXboxPerformanceFrequency / kNsPerSecond;
}

int32_t XBOXAPI QueryPerformanceCounter(xmem::GuestPtr<int64_t> count) {
    // Deterministic mode (spec M4b-D4): the kernel's virtual clock, on the same 733,333,333 Hz scale.
    if (const std::optional<uint64_t> virtual_ns = xkrnl::read_virtual_clock_ns()) {
        *count = int64_t(performance_ticks_from_ns(*virtual_ns));
        return 1;
    }
    *count = int64_t(performance_ticks_from_ns(xplat_monotonic_ns()));
    return 1;
}

const std::vector<xkrnl::XdkReplacement>& time_replacements() {
    static const std::vector<xkrnl::XdkReplacement> list = {
        {"QueryPerformanceCounter", reinterpret_cast<const void*>(&QueryPerformanceCounter), xkrnl::CallConv::Stdcall},
    };
    return list;
}

}  // namespace xapi
