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
        last_game_ticks_ = game_ticks_();
        if (tick_count_) last_tick_count_ = tick_count_();
        return std::nullopt;
    }
    if (frames - last_frames_ < frames_per_line_) return std::nullopt;
    const double host_s = double(host_ns - last_ns_) / 1e9;
    const double fps = double(frames - last_frames_) / host_s;
    // How far the game's clock is from host time over this interval (spec M3a criterion 3, plan ruling P5). The game
    // counts time in ticks of the 733.33 MHz counter that QueryPerformanceFrequency reports (spec M3a-D6), so the
    // ticks, divided by that frequency, give its supplied clock's elapsed seconds.
    // The hybrid provider calls the game's own QPC: drift exposes an unpatched
    // RDTSC. The native provider derives ticks from the runtime clock also used
    // for host timing; near-zero drift there does not independently prove pacing.
    const uint64_t now_game_ticks = game_ticks_();
    const double game_s = double(now_game_ticks - last_game_ticks_) / double(xapi::kXboxPerformanceFrequency);
    double drift_percent = (game_s - host_s) / host_s * 100.0;
    // The conversion rounds down to whole ticks, so the value can be a tiny negative number, which printf would show
    // as "-0.00". Anything below the printed precision is shown as 0.
    if (std::fabs(drift_percent) < 0.005) drift_percent = 0.0;
    char line[192];
    int length = std::snprintf(line, sizeof line, "frame %llu: %.2f fps, game QPC drift %.2f%%",
                               static_cast<unsigned long long>(frames), fps, drift_percent);
    // Logic catch-up (spec M16-D12): the hook's tick count over the same window.
    if (tick_count_) {
        const uint64_t now_tick_count = tick_count_();
        const double ticks_per_second = double(now_tick_count - last_tick_count_) / host_s;
        length += std::snprintf(line + length, sizeof line - size_t(length), ", game %.2f ticks/s", ticks_per_second);
        last_tick_count_ = now_tick_count;
    }
    // Spec M18-D10: the game's own tick when the line is written.
    if (game_tick_) {
        if (const std::optional<uint32_t> tick = game_tick_())
            std::snprintf(line + length, sizeof line - size_t(length), ", tick %u", unsigned(*tick));
    }
    last_frames_ = frames;
    last_ns_ = host_ns;
    last_game_ticks_ = now_game_ticks;
    return std::string(line);
}

}  // namespace host
