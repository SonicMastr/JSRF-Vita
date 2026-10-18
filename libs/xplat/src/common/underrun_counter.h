#pragma once
// The playback device's underruns (spec M18-D5 "Audio counters and thresholds"): SDL's get-callback asks the stream for
// bytes beyond those it holds (additional_amount > 0), counted once the stream has had audio for 2 s, so the start of
// output, before the game's mix clock settles, does not count. Pure C++ so it is tested on every host; src/sdl/audio.cpp
// feeds it. Lock-free: the game's mix clock queues and SDL's audio thread asks.
#include <atomic>
#include <cstdint>

namespace xplat::detail {

class UnderrunCounter {
public:
    static constexpr uint64_t kSettleNs = 2'000'000'000;   // M18-D5: "after the first 2 s of output"

    // Audio was queued at `now_ns`: the first time starts the 2 s.
    void queued(uint64_t now_ns);
    // SDL asked at `now_ns` for `additional_bytes` more than the stream held.
    void requested(uint64_t now_ns, int additional_bytes);
    uint64_t underruns() const { return underruns_.load(std::memory_order_relaxed); }

private:
    std::atomic<uint64_t> start_ns_{0};   // 0: nothing queued yet
    std::atomic<uint64_t> underruns_{0};
};

}  // namespace xplat::detail
