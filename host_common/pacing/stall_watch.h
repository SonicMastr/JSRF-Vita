#pragma once
// Spec M19-D15 part 2: a log line for a game that stopped ticking. The device's s65 run hung during the stage load and its log simply
// ended; nothing said what the threads were doing. The render loop's idle turns (it wakes about every 16 ms even with no frame to
// execute, so it runs while the game thread and the draw thread are stuck) call update() with the game's tick counter
// (pacing/game_tick.h). When the counter has not changed for `threshold_ns` the watch answers true once, again each `repeat_ns` after,
// and stops at kMaxReports so a long hang writes a few lines, not thousands. A tick that moves, or no game object yet (nullopt), starts
// the next episode afresh.
#include <cstdint>
#include <optional>

namespace host::pacing {

class StallWatch {
public:
    static constexpr unsigned kMaxReports = 3;

    StallWatch(uint64_t threshold_ns, uint64_t repeat_ns) : threshold_ns_(threshold_ns), repeat_ns_(repeat_ns) {}

    // True when this call is one to log.
    bool update(uint64_t now_ns, std::optional<uint32_t> tick);
    // How long the tick has stood still as of `now_ns` (0 before the first tick).
    uint64_t stalled_ns(uint64_t now_ns) const { return watching_ ? now_ns - since_ns_ : 0; }
    unsigned reports() const { return reports_; }
    uint32_t tick() const { return tick_; }

private:
    uint64_t threshold_ns_, repeat_ns_;
    bool watching_ = false;
    uint32_t tick_ = 0;
    uint64_t since_ns_ = 0;   // when the tick took its present value (as the watch first saw it)
    unsigned reports_ = 0;
};

}  // namespace host::pacing
