#include "thread_census.h"

#include <xplat/xplat.h>

#include <cstdarg>
#include <cstdio>

#include "thread_layout.h"

namespace host {
namespace {

using Holder = rhi::FrameQueue::Holder;

// The Vita has four CPUs in sceKernelGetSystemInfo's cpuInfo (the application's 0-2 and the system's 3).
constexpr int kMaxCpus = 4;
constexpr size_t kMaxThreads = 64;   // xplat's registry holds at most this many

#if defined(__GNUC__)
__attribute__((format(printf, 1, 2)))
#endif
std::string printf_string(const char* format, ...) {
    char buffer[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(buffer, sizeof buffer, format, args);
    va_end(args);
    return buffer;
}

// Microseconds or nanoseconds over `frames`, as milliseconds a frame.
double ms_a_frame_us(uint64_t us, uint64_t frames) {
    return double(us) / 1000.0 / double(frames);
}
double ms_a_frame_ns(uint64_t ns, uint64_t frames) {
    return double(ns) / 1e6 / double(frames);
}

const ThreadSample* find_thread(const std::vector<ThreadSample>& threads, uint64_t id) {
    for (const ThreadSample& t : threads)
        if (t.id == id) return &t;
    return nullptr;
}

}  // namespace

std::vector<ThreadSample> sample_registered_threads() {
    std::vector<ThreadSample> threads;
    xplat_thread_record records[kMaxThreads];
    const size_t registered = xplat_thread_registry(records, kMaxThreads);
    for (size_t i = 0; i < registered && i < kMaxThreads; ++i) {
        ThreadSample t;
        t.id = records[i].id;
        t.name = records[i].name;
        xplat_thread_stats stats{};
        if (xplat_thread_stats_of(t.id, &stats)) {
            t.has_stats = true;
            t.run_us = stats.run_us;
            t.last_cpu = stats.last_cpu;
            t.cpu_changes = stats.cpu_changes;
            t.priority = stats.priority;
            t.affinity = stats.affinity;
        }
        threads.push_back(std::move(t));
    }
    return threads;
}

std::vector<std::string> thread_log_lines(const std::vector<ThreadSample>& threads, std::set<uint64_t>* logged) {
    std::vector<std::string> lines;
    for (const ThreadSample& t : threads) {
        if (!t.has_stats) continue;
        if (logged && !logged->insert(t.id).second) continue;   // logged when it first appeared
        lines.push_back(format_thread_line(t.name.c_str(), t.priority, t.affinity));
    }
    return lines;
}

CensusSample take_census_sample(const rhi::FrameQueue& queue, const RenderLoopCounters& counters, uint64_t frame,
                                std::optional<uint32_t> tick, uint64_t now_ns) {
    CensusSample s;
    s.frame = frame;
    s.tick = tick;
    s.now_ns = now_ns;
    s.threads = sample_registered_threads();
    xplat_cpu_stats cpus[kMaxCpus] = {};
    const int count = xplat_read_cpu_stats(cpus, kMaxCpus);
    for (int i = 0; i < count; ++i) s.cpus.push_back(CpuSample{cpus[i].idle_us, cpus[i].switches});
    s.waits = queue.wait_stats();
    s.fence_idle_ns = counters.fence_idle_ns;
    return s;
}

std::vector<std::string> census_window_lines(const std::string& label, const CensusSample& first,
                                             const CensusSample& last) {
    std::vector<std::string> lines;
    const char* w = label.c_str();
    const uint64_t frames = last.frame > first.frame ? last.frame - first.frame : 1;
    const uint64_t wall_ns = last.now_ns - first.now_ns;
    const std::string ticks = first.tick && last.tick ? std::to_string(*last.tick - *first.tick) : "?";
    // %llu with casts: one spelling for the 64-bit counters on every host. (%zu and %ju work on the Vita too, where xplat
    // rewrites them for newlib, which reads no C99 length modifier: libs/xplat/src/vita/printf_wrap.cpp.)
    lines.push_back(printf_string("thread census %s: %llu frames, %s ticks, %.2f ms a frame", w,
                                  static_cast<unsigned long long>(frames), ticks.c_str(), ms_a_frame_ns(wall_ns, frames)));

    uint64_t threads_run_us = 0;
    for (const ThreadSample& end : last.threads) {
        const ThreadSample* start = find_thread(first.threads, end.id);
        const char* name = end.name.c_str();
        const unsigned long long id = static_cast<unsigned long long>(end.id);
        if (!end.has_stats) {
            // Gone at the end: it ran, but what it ran in the window cannot be told apart from what it ran before.
            lines.push_back(start && start->has_stats
                                ? printf_string("thread census %s %s (0x%llx): exited during the window", w, name, id)
                                : printf_string("thread census %s %s (0x%llx): no statistics on this platform", w, name, id));
            continue;
        }
        // A thread created during the window ran only inside it.
        const uint64_t run_us = end.run_us - (start && start->has_stats ? start->run_us : 0);
        const int32_t changes = end.cpu_changes - (start && start->has_stats ? start->cpu_changes : 0);
        threads_run_us += run_us;
        lines.push_back(printf_string("thread census %s %s (0x%llx): %.2f ms a frame on cpu %d, %d cpu changes, "
                                      "priority %d, cpus 0x%x",
                                      w, name, id, ms_a_frame_us(run_us, frames), int(end.last_cpu), int(changes),
                                      int(end.priority), unsigned(end.affinity)));
    }
    // Threads registered at the start that left the registry (joined) are not reported: their run time is not
    // knowable at the end either.

    if (!first.cpus.empty() && first.cpus.size() == last.cpus.size()) {
        uint64_t busy_us = 0;
        for (size_t i = 0; i < last.cpus.size(); ++i) {
            const uint64_t idle_us = last.cpus[i].idle_us - first.cpus[i].idle_us;
            const uint32_t switches = last.cpus[i].switches - first.cpus[i].switches;
            const uint64_t wall_us = wall_ns / 1000;
            busy_us += wall_us > idle_us ? wall_us - idle_us : 0;
            lines.push_back(printf_string("thread census %s cpu%u: idle %.2f ms a frame, %u switches", w, unsigned(i),
                                          ms_a_frame_us(idle_us, frames), unsigned(switches)));
        }
        const uint64_t other_us = busy_us > threads_run_us ? busy_us - threads_run_us : 0;
        lines.push_back(printf_string("thread census %s other work: %.2f ms a frame", w, ms_a_frame_us(other_us, frames)));
    }

    const auto holder = [&](Holder h) {
        return ms_a_frame_ns(last.waits.acquire_ns[size_t(h)] - first.waits.acquire_ns[size_t(h)], frames);
    };
    lines.push_back(printf_string(
        "thread census %s waits: game acquire %.2f (gpu fence %.2f, queued %.2f, executing %.2f, other %.2f), "
        "render pop %.2f, render fence idle %.2f ms a frame",
        w, ms_a_frame_ns(last.waits.acquire_total_ns() - first.waits.acquire_total_ns(), frames),
        holder(Holder::GpuFence), holder(Holder::Queued), holder(Holder::Executing), holder(Holder::Other),
        ms_a_frame_ns(last.waits.pop_wait_ns - first.waits.pop_wait_ns, frames),
        ms_a_frame_ns(last.fence_idle_ns - first.fence_idle_ns, frames)));
    return lines;
}

CensusWindows::CensusWindows(std::vector<MeasureWindow> windows)
    : tracker_(std::move(windows)), first_(tracker_.windows().size()) {}

std::vector<std::string> CensusWindows::on_frame(uint64_t frame, std::optional<uint32_t> tick,
                                                 const std::function<CensusSample()>& sample) {
    std::vector<std::string> lines;
    if (!tracker_.on_frame(frame, tick, opened_, closed_)) return lines;
    const CensusSample now = sample();
    for (const size_t i : opened_) first_[i] = now;
    for (const size_t i : closed_) {
        const std::vector<std::string> window = census_window_lines(tracker_.windows()[i].label(), first_[i], now);
        lines.insert(lines.end(), window.begin(), window.end());
        first_[i] = CensusSample{};   // its threads are no longer needed
    }
    return lines;
}

std::vector<std::string> CensusWindows::unfinished_lines() const {
    std::vector<std::string> lines;
    for (size_t i = 0; i < tracker_.windows().size(); ++i)
        if (tracker_.state(i) != WindowTracker::State::Closed)
            lines.push_back("thread census " + tracker_.windows()[i].label() + ": not reached");
    return lines;
}

}  // namespace host
