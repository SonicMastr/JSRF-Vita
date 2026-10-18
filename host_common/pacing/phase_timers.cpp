#include "pacing/phase_timers.h"

#include <cstdio>
#include <cstdlib>

namespace host::pacing {

CpuIdle read_cpu_idle() {
    CpuIdle idle;
    xplat_cpu_stats stats[kPhaseCpus] = {};
    idle.cpus = xplat_read_cpu_stats(stats, kPhaseCpus);
    for (int i = 0; i < idle.cpus; ++i) idle.idle_us[i] = stats[i].idle_us;
    return idle;
}

std::string format_phase_line(const PhaseWindow& w) {
    const auto mean_ms = [](uint64_t ns, uint64_t count) { return count ? double(ns) / 1e6 / double(count) : 0.0; };
    char line[320];
    int n = std::snprintf(line, sizeof line, "phases: update %.2f, draw %.2f, swap %.2f ms a tick; ",
                          mean_ms(w.update_ns, w.updates), mean_ms(w.draw_ns, w.draws), mean_ms(w.swap_ns, w.swaps));
    if (w.cpus == 0) {
        n += std::snprintf(line + n, sizeof line - size_t(n), "draw-phase idle not on this platform");
    } else {
        n += std::snprintf(line + n, sizeof line - size_t(n), "draw-phase idle");
        for (int c = 0; c < w.cpus; ++c)
            n += std::snprintf(line + n, sizeof line - size_t(n), "%s cpu%d %.2f", c ? "," : "", c,
                               mean_ms(w.draw_idle_us[c] * 1000, w.draws));
        n += std::snprintf(line + n, sizeof line - size_t(n), " ms");
    }
    n += std::snprintf(line + n, sizeof line - size_t(n), "; frames %llu-%llu, ticks %u-%u",
                       static_cast<unsigned long long>(w.first_frame), static_cast<unsigned long long>(w.last_frame),
                       unsigned(w.first_tick), unsigned(w.last_tick));
    if (w.unpresented)
        std::snprintf(line + n, sizeof line - size_t(n), "; unpresented ticks %llu (%.2f ms each)",
                      static_cast<unsigned long long>(w.unpresented), mean_ms(w.unpresented_ns, w.unpresented));
    return line;
}

PhaseTimers::PhaseTimers(uint32_t frames_per_line)
    : frames_per_line_(frames_per_line ? frames_per_line : 30), lock_(xplat_mutex_create()) {
    if (!lock_) {
        std::fprintf(stderr, "phase timers: cannot create the mutex\n");
        std::abort();
    }
}

PhaseTimers::~PhaseTimers() {
    xplat_mutex_destroy(lock_);
}

void PhaseTimers::on_draw_tick(uint64_t now_ns, const CpuIdle& idle, uint32_t tick) {
    if (last_ == Point::SwapExit) {
        current_.update_ns += now_ns - last_ns_;
        ++current_.updates;
    } else if (last_ == Point::DrawTick) {
        // The previous tick reached no Swap: its interval holds its draw (without the scene) and this tick's update.
        current_.unpresented_ns += now_ns - last_ns_;
        ++current_.unpresented;
    }
    if (!window_has_tick_) current_.first_tick = tick;
    window_has_tick_ = true;
    current_.last_tick = tick;
    draw_tick_ns_ = now_ns;
    idle_at_draw_tick_ = idle;
    last_ = Point::DrawTick;
    last_ns_ = now_ns;
}

void PhaseTimers::on_swap_entry(uint64_t now_ns, const CpuIdle& idle) {
    // A Swap without a hook before it (pacing modes 1 and 2 never reach the hook, nor do the frames before the first
    // update) has no draw phase to measure.
    if (last_ == Point::DrawTick) {
        current_.draw_ns += now_ns - draw_tick_ns_;
        ++current_.draws;
        const int cpus = idle.cpus < idle_at_draw_tick_.cpus ? idle.cpus : idle_at_draw_tick_.cpus;
        current_.cpus = cpus;
        for (int c = 0; c < cpus; ++c) current_.draw_idle_us[c] += idle.idle_us[c] - idle_at_draw_tick_.idle_us[c];
    }
    swap_entry_ns_ = now_ns;
    last_ = Point::SwapEntry;
    last_ns_ = now_ns;
}

void PhaseTimers::on_swap_exit(uint64_t now_ns, uint64_t frame) {
    if (last_ == Point::SwapEntry) {
        current_.swap_ns += now_ns - swap_entry_ns_;
        ++current_.swaps;
    }
    last_ = Point::SwapExit;
    last_ns_ = now_ns;
    if (frames_ == 0) current_.first_frame = frame;
    current_.last_frame = frame;
    if (++frames_ < frames_per_line_) return;
    xplat_mutex_lock(lock_);
    published_ = current_;
    ++published_serial_;
    xplat_mutex_unlock(lock_);
    current_ = PhaseWindow{};
    frames_ = 0;
    window_has_tick_ = false;
}

bool PhaseTimers::take_window(PhaseWindow& out) {
    xplat_mutex_lock(lock_);
    const bool fresh = published_serial_ != taken_serial_;
    if (fresh) {
        out = published_;
        taken_serial_ = published_serial_;
    }
    xplat_mutex_unlock(lock_);
    return fresh;
}

PhaseTimers& phase_timers() {
    static PhaseTimers timers;   // constructed before the guest runs: the host takes it when it installs the hook
    return timers;
}

void phase_draw_tick(uint32_t tick) {
    phase_timers().on_draw_tick(xplat_monotonic_ns(), read_cpu_idle(), tick);
}

void phase_swap_began() {
    phase_timers().on_swap_entry(xplat_monotonic_ns(), read_cpu_idle());
}

void phase_swap_ended(uint64_t frame) {
    phase_timers().on_swap_exit(xplat_monotonic_ns(), frame);
}

}  // namespace host::pacing
