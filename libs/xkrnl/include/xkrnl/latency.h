#pragma once
// Latency histograms for M18's audio counters (spec M18-D5 "Audio counters and thresholds", committed in T0a so that
// base has them): the mix clock's late ticks (xdsound) and CRI's ADX server's wake-to-run time (this kernel). Host
// state only: recording a sample changes nothing the guest can see, so deterministic runs stay byte-identical.
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace xkrnl {

struct LatencySummary {
    uint64_t count = 0;
    uint64_t over = 0;       // samples above the histogram's threshold
    uint64_t p50_ns = 0;     // the median, to the bin
    uint64_t p99_ns = 0;
    uint64_t max_ns = 0;     // exact
};

// 20 us bins up to 50 ms, one bin for everything longer, the exact maximum, and a count of the samples above a
// threshold the owner chooses (exact, not to the bin). record() takes no lock (relaxed atomics), from any thread;
// summary() reads a consistent-enough copy: a sample recorded meanwhile may be counted in one field and not another.
class LatencyHistogram {
public:
    static constexpr uint64_t kBinNs = 20'000;
    static constexpr size_t kBins = 2500;   // 2500 x 20 us = 50 ms

    explicit LatencyHistogram(uint64_t threshold_ns);
    void record(uint64_t ns);
    // A percentile is the upper edge of the bin that holds its sample (the rank ceil(p * count)), capped at the exact
    // maximum; one in the last bin is the maximum.
    LatencySummary summary() const;
    void reset();   // tests

private:
    uint64_t threshold_ns_;
    std::array<std::atomic<uint32_t>, kBins + 1> bins_;   // the last bin holds every sample of 50 ms or more
    std::atomic<uint64_t> over_{0};
    std::atomic<uint64_t> max_{0};
};

// CRI's ADX server's wake-to-run latency (spec M18-D1, D5): from the NtResumeThread that brought a self-suspended
// thread's count to 0 to that thread's return from its NtSuspendThread. The server (0x0013B2A0) is the only thread
// that suspends itself (facts §7; ps_thread.cpp). Threshold: 16.68 ms, one field (D5's maximum).
LatencyHistogram& self_resume_latency();

}  // namespace xkrnl
