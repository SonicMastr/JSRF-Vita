#include "frame_stats.h"

#include <xapi/time.h>

#include <cmath>
#include <cstdio>

namespace host {

std::optional<std::string> FrameStats::on_frame(uint64_t frames, uint64_t host_ns) {
    if (!started_) {
        started_ = true;
        last_frames_ = frames;
        last_ns_ = host_ns;
        return std::nullopt;
    }
    if (frames - last_frames_ < kFramesPerLine) return std::nullopt;
    const double host_s = double(host_ns - last_ns_) / 1e9;
    const double fps = double(frames - last_frames_) / host_s;
    // The game's QueryPerformanceCounter replacement turns the same host clock into 733.33 MHz ticks (spec M3a-D6).
    // Converting this interval through it and back shows how far the game's time is from host time: about 0% when the
    // replacement is in place, about +300% if the original RDTSC ran.
    // This is 0% by construction, because the line uses the replacement's own conversion. What it proves is that the
    // conversion has the right scale; the registry proves the game calls it. Do not read the 0% as a measurement of
    // the game's own timing.
    const uint64_t game_ticks = xapi::performance_ticks_from_ns(host_ns) - xapi::performance_ticks_from_ns(last_ns_);
    const double game_s = double(game_ticks) / double(xapi::kXboxPerformanceFrequency);
    double drift_percent = (game_s - host_s) / host_s * 100.0;
    // The conversion rounds down to whole ticks, so the value can be a tiny negative number, which printf would show
    // as "-0.00". Anything below the printed precision is shown as 0.
    if (std::fabs(drift_percent) < 0.005) drift_percent = 0.0;
    char line[96];
    std::snprintf(line, sizeof line, "frame %llu: %.2f fps, game QPC drift %.2f%%",
                  static_cast<unsigned long long>(frames), fps, drift_percent);
    last_frames_ = frames;
    last_ns_ = host_ns;
    return std::string(line);
}

}  // namespace host
