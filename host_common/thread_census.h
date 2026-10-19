#pragma once
// The thread census (spec M18-D1; M17's Task F0, docs/superpowers/notes/2026-10-17-m17-frame-prep-design.md:647-699,
// with that review's fixes at L1175-1176): per measurement window, how long each thread the host knows ran, where it
// ran, how idle each CPU was, how much CPU time went to threads the process cannot name (libgxm's display queue,
// system threads), and the hand-off waits between the game and render threads, the game's split by who held the
// recording it waited for (rhi::FrameQueue::wait_stats). A PS Vita measurement (--thread-census is refused on a PC
// build): the statistics come from xplat, which has them on the Vita only (xplat_thread_stats_of, xplat_read_cpu_stats).
//
// It samples at a window's first and last frame only, on the render thread, from the render loop's frame_presented
// hook, and logs a window's lines when it closes.
#include <rhi/rhi.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "measure_windows.h"
#include "render_loop.h"

namespace host {

struct ThreadSample {
    uint64_t id = 0;            // xplat_thread_current_id() of the thread (the SceUID on the Vita)
    std::string name;
    bool has_stats = false;     // false: the thread is gone, or the platform gives no statistics
    uint64_t run_us = 0;
    int32_t last_cpu = -1;
    int32_t cpu_changes = 0;
    int32_t priority = 0;
    uint32_t affinity = 0;
};

struct CpuSample {
    uint64_t idle_us = 0;
    uint32_t switches = 0;
};

// Everything the census reads at one frame.
struct CensusSample {
    uint64_t frame = 0;                  // the render loop's count of presented frames
    std::optional<uint32_t> tick;        // game+0x87E0, when the game object exists
    uint64_t now_ns = 0;                 // host time (xplat_monotonic_ns)
    std::vector<ThreadSample> threads;   // every registered thread
    std::vector<CpuSample> cpus;         // empty where the platform gives none
    rhi::FrameQueue::WaitStats waits;
    uint64_t fence_idle_ns = 0;          // RenderLoopCounters::fence_idle_ns
};

// Every registered thread with its statistics (where the platform has them), as take_census_sample reads them.
std::vector<ThreadSample> sample_registered_threads();

// Spec M18-D10's thread log: "thread <name>: priority <p>, cpus 0x<mask>, queue <individual|common>"
// (thread_layout.h format_thread_line) for each thread that has statistics, in registry order. With `logged`, only the
// threads whose ids are not in it yet, which it then holds: the host logs each thread once when it first appears, and
// every thread again in each census window. A desktop gives no statistics, so no lines.
std::vector<std::string> thread_log_lines(const std::vector<ThreadSample>& threads, std::set<uint64_t>* logged);

// Reads the sample from xplat's registry and statistics, the queue and the render loop's counters.
CensusSample take_census_sample(const rhi::FrameQueue& queue, const RenderLoopCounters& counters, uint64_t frame,
                                std::optional<uint32_t> tick, uint64_t now_ns);

// One window's lines from its first and last samples (the census's arithmetic, kept apart so tests can feed synthetic
// samples). Values "a frame" are the window's differences divided by its frames, last.frame - first.frame:
//   thread census <w>: <frames> frames, <ticks> ticks, <ms> ms a frame
//   thread census <w> <name> (0x<id>): <ms> ms a frame on cpu <c>, <n> cpu changes, priority <p>, cpus 0x<mask>
//       (or "...: exited during the window" when the thread's statistics are gone at the end, or "...: no statistics
//       on this platform" when it had none at either end; a thread created during the window counts from 0)
//   thread census <w> cpu<i>: idle <ms> ms a frame, <n> switches
//   thread census <w> other work: <ms> ms a frame
//       (the CPUs' busy time, wall time less idle time summed over the CPUs, less the run time of every thread with
//       statistics: the time of threads the process did not register; omitted without CPU statistics)
//   thread census <w> waits: game acquire <ms> (gpu fence <a>, queued <b>, executing <c>, other <d>), render pop <ms>,
//       render fence idle <ms> ms a frame
// <ticks> is "?" when either sample has no tick. Milliseconds have two decimals.
std::vector<std::string> census_window_lines(const std::string& label, const CensusSample& first,
                                             const CensusSample& last);

class CensusWindows {
public:
    explicit CensusWindows(std::vector<MeasureWindow> windows);
    bool empty() const { return tracker_.empty(); }
    // One presented frame. Calls `sample` only when a window opens or closes on this frame (once for both), and
    // returns the lines of every window that closed.
    std::vector<std::string> on_frame(uint64_t frame, std::optional<uint32_t> tick,
                                      const std::function<CensusSample()>& sample);
    // "thread census <w>: not reached" for every window that never closed (the host logs them at exit).
    std::vector<std::string> unfinished_lines() const;

private:
    WindowTracker tracker_;
    std::vector<CensusSample> first_;   // per window, its first sample once it opened
    std::vector<size_t> opened_, closed_;
};

}  // namespace host
