#include "run_measurements.h"

#include <xd3d8/xd3d8.h>

#include "audio_stats.h"
#include "log.h"
#include "pacing/game_tick.h"
#include "pacing/phase_timers.h"

namespace host {

void set_up_measurements(const Options& o) {
    xd3d8::set_discard_recording(o.d3d_discard);
    if (o.d3d_discard)
        log::write(log::Level::Info, "d3d: recording discarded: no draw or texture reaches the renderer "
                                     "(--d3d-discard, spec M18-D1)");
}

RunMeasurements::RunMeasurements(const Options& o, const rhi::FrameQueue& queue)
    : queue_(queue), census_(o.thread_census_windows), phase_timers_(o.game_phase_timers && !o.deterministic) {}

void RunMeasurements::frame_presented(uint64_t frames, uint64_t now_ns) {
    // Spec M18-D5: the audio counters, always (base has them), every 600 presented frames.
    if (frames % kAudioLineFrames == 0)
        log::write(log::Level::Info, "%s", format_audio_line(read_audio_counters()).c_str());
    if (phase_timers_) {
        pacing::PhaseWindow window;
        if (pacing::phase_timers().take_window(window))
            log::write(log::Level::Info, "%s", pacing::format_phase_line(window).c_str());
    }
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
    log::write(log::Level::Info, "%s", format_audio_line(read_audio_counters()).c_str());
}

}  // namespace host
