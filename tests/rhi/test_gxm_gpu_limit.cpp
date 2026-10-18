// The GPU-limit signals of spec M18-D1 (stop rule G1), on synthetic times: the Vita core times its notification waits
// and stamps each frame's last scene and display callback (gpu_waits_vita.cpp, display_vita.cpp), and this arithmetic
// turns them into the per-window lines.
#include <doctest/doctest.h>

#include <string>
#include <vector>

#include "gxm/m17/gpu_limit.h"

using namespace rhi::gxm::m17;

TEST_CASE("M18-D1: the queued part of a GPU wait is its overlap with the time a frame was queued") {
    CHECK(queued_part(3'000'000, 0) == 0);                  // nothing queued when the wait ended
    CHECK(queued_part(3'000'000, 1'000'000) == 1'000'000);  // a frame arrived 1 ms before the wait ended
    CHECK(queued_part(3'000'000, 9'000'000) == 3'000'000);  // queued throughout
}

TEST_CASE("M18-D1: a callback right after the previous flip is display-bound; one after a gap is a GPU sample") {
    // Submitted at 100 ms; the previous callback returned at 110 ms.
    const FragmentSample held = fragment_sample(7, 100'000'000, 110'100'000, 110'000'000);   // 0.1 ms after it
    CHECK(held.frame == 7);
    CHECK(held.display_bound);
    CHECK(held.latency_ns == 10'100'000);
    const FragmentSample waited = fragment_sample(8, 100'000'000, 117'000'000, 110'000'000);   // 7 ms after it
    CHECK_FALSE(waited.display_bound);
    CHECK(waited.latency_ns == 17'000'000);
    CHECK_FALSE(fragment_sample(1, 5, 9, 0).display_bound);   // the first frame has no previous callback
    CHECK(fragment_sample(1, 9, 5, 0).latency_ns == 0);       // never negative
}

TEST_CASE("M18-D1: GPU-limit windows sum waits per frame and the GPU samples' mean, max and count over 15.5 ms") {
    GpuLimitWindows w({{10, 13}, {100, 200}});
    for (uint64_t frame = 9; frame <= 14; ++frame) w.add_frame(frame, 2'000'000, 500'000);
    w.add_fragment(FragmentSample{10, 12'000'000, false});
    w.add_fragment(FragmentSample{11, 16'000'000, false});   // over 15.5 ms
    w.add_fragment(FragmentSample{12, 40'000'000, true});    // display-bound: not a GPU sample
    w.add_fragment(FragmentSample{14, 99'000'000, false});   // outside the window
    const std::vector<std::string> lines = w.lines();
    REQUIRE(lines.size() == 2);
    CHECK(lines[0] == "GXM gpu window 10-13: gpu waits 2.00 ms a frame (0.50 with a frame queued); submit to fragment "
                      "mean 14.00 ms, max 16.00 ms, 1 of 2 frames over 15.5 ms, 1 display-bound");
    CHECK(lines[1] == "GXM gpu window 100-200: gpu waits 0.00 ms a frame (0.00 with a frame queued); submit to fragment: "
                      "no GPU-bound frame, 0 display-bound");
}
