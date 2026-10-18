#include "run_measurements.h"

#include "log.h"
#include "pacing/game_tick.h"

namespace host {

RunMeasurements::RunMeasurements(const Options& o, const rhi::FrameQueue& queue)
    : queue_(queue), census_(o.thread_census_windows) {}

void RunMeasurements::frame_presented(uint64_t frames, uint64_t now_ns) {
    if (!census_.empty()) {
        const std::optional<uint32_t> tick = pacing::read_game_tick();
        for (const std::string& line : census_.on_frame(frames, tick, [&] {
                 return take_census_sample(queue_, counters_, frames, tick, now_ns);
             }))
            log::write(log::Level::Info, "%s", line.c_str());
    }
}

void RunMeasurements::run_ended() {
    for (const std::string& line : census_.unfinished_lines()) log::write(log::Level::Info, "%s", line.c_str());
}

}  // namespace host
