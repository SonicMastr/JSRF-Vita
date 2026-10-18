// The latency histograms behind M18's audio counters (spec M18-D5): percentiles to the 20 us bin, the exact maximum,
// the count above a threshold, and the overflow bin past 50 ms.
#include <doctest/doctest.h>
#include <xkrnl/latency.h>

using xkrnl::LatencyHistogram;
using xkrnl::LatencySummary;

TEST_CASE("M18-D5: an empty histogram summarizes to zeros") {
    LatencyHistogram h(10'000'000);
    const LatencySummary s = h.summary();
    CHECK(s.count == 0);
    CHECK(s.over == 0);
    CHECK(s.p50_ns == 0);
    CHECK(s.p99_ns == 0);
    CHECK(s.max_ns == 0);
}

TEST_CASE("M18-D5: percentiles are the upper edge of their sample's 20 us bin, capped at the exact maximum") {
    LatencyHistogram h(10'000'000);
    // 98 samples of 105 us (bin 5: 100-120 us), one of 3.3 ms and one of 12.5 ms.
    for (int i = 0; i < 98; ++i) h.record(105'000);
    h.record(3'300'000);
    h.record(12'500'000);
    const LatencySummary s = h.summary();
    CHECK(s.count == 100);
    CHECK(s.p50_ns == 120'000);     // rank 50 is in bin 5, whose upper edge is 120 us
    CHECK(s.p99_ns == 3'320'000);   // rank 99 is the 3.3 ms sample: bin 165, edge 3.32 ms
    CHECK(s.max_ns == 12'500'000);  // exact
    CHECK(s.over == 1);             // only the 12.5 ms sample is above 10 ms
}

TEST_CASE("M18-D5: a sample at the threshold is not over it, and one past 50 ms lands in the overflow bin") {
    LatencyHistogram h(10'000'000);
    h.record(10'000'000);   // exactly 10 ms: not later than 10 ms
    h.record(80'000'000);   // 80 ms: past the last bin
    const LatencySummary s = h.summary();
    CHECK(s.over == 1);
    CHECK(s.max_ns == 80'000'000);
    CHECK(s.p99_ns == 80'000'000);   // the overflow bin's percentile is the maximum
    CHECK(s.p50_ns == 10'020'000);   // rank 1: the 10 ms sample's bin, 500, has its upper edge at 10.02 ms
    h.reset();
    CHECK(h.summary().count == 0);
}

TEST_CASE("M18-D5: one sample's percentiles do not pass the maximum") {
    LatencyHistogram h(1'000'000);
    h.record(5'000);   // 5 us, in bin 0 whose upper edge is 20 us
    const LatencySummary s = h.summary();
    CHECK(s.p50_ns == 5'000);
    CHECK(s.p99_ns == 5'000);
}
