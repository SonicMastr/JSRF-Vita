#include "xapi/time.h"

#include <xplat/xplat.h>

namespace xapi {

uint64_t performance_ticks_from_ns(uint64_t ns) {
    constexpr uint64_t kNsPerSecond = 1'000'000'000;
    const uint64_t seconds = ns / kNsPerSecond;
    const uint64_t rest_ns = ns % kNsPerSecond;
    // rest_ns < 1e9 and the frequency < 1e9, so their product is below 1e18 and fits in 64 bits.
    return seconds * kXboxPerformanceFrequency + rest_ns * kXboxPerformanceFrequency / kNsPerSecond;
}

int32_t XBOXAPI QueryPerformanceCounter(int64_t* count) {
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
