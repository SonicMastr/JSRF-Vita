#include "xkrnl/latency.h"

#include <algorithm>

namespace xkrnl {

LatencyHistogram::LatencyHistogram(uint64_t threshold_ns) : threshold_ns_(threshold_ns) {
    reset();
}

void LatencyHistogram::record(uint64_t ns) {
    const size_t bin = size_t(std::min<uint64_t>(ns / kBinNs, kBins));
    bins_[bin].fetch_add(1, std::memory_order_relaxed);
    if (ns > threshold_ns_) over_.fetch_add(1, std::memory_order_relaxed);
    uint64_t seen = max_.load(std::memory_order_relaxed);
    while (ns > seen && !max_.compare_exchange_weak(seen, ns, std::memory_order_relaxed)) {}
}

LatencySummary LatencyHistogram::summary() const {
    LatencySummary s;
    s.max_ns = max_.load(std::memory_order_relaxed);
    s.over = over_.load(std::memory_order_relaxed);
    uint64_t counts[kBins + 1];
    uint64_t total = 0;
    for (size_t i = 0; i <= kBins; ++i) total += counts[i] = bins_[i].load(std::memory_order_relaxed);
    s.count = total;
    if (total == 0) return s;
    const auto percentile = [&](uint64_t per_mille) {
        const uint64_t rank = (total * per_mille + 999) / 1000;   // ceil(p * count), at least 1
        uint64_t seen = 0;
        for (size_t i = 0; i <= kBins; ++i) {
            seen += counts[i];
            if (seen >= rank) return i == kBins ? s.max_ns : std::min<uint64_t>((i + 1) * kBinNs, s.max_ns);
        }
        return s.max_ns;
    };
    s.p50_ns = percentile(500);
    s.p99_ns = percentile(990);
    return s;
}

void LatencyHistogram::reset() {
    for (std::atomic<uint32_t>& bin : bins_) bin.store(0, std::memory_order_relaxed);
    over_.store(0, std::memory_order_relaxed);
    max_.store(0, std::memory_order_relaxed);
}

namespace {
// At namespace scope, made before main: the first sample comes from a guest thread under the dispatcher lock, where a
// function-local static's first-use lock would be one lock too many.
LatencyHistogram g_self_resume_latency(16'683'333);   // one NTSC field, 1/59.94 s
}  // namespace

LatencyHistogram& self_resume_latency() {
    return g_self_resume_latency;
}

}  // namespace xkrnl
