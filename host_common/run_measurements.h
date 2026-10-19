#pragma once
// M18's host-side instruments (spec M18-D1, D10), set up the same way by both hosts: what the render thread does for
// them at every presented frame and at the end of the run. Each instrument logs only when its option asks for it.
#include <rhi/rhi.h>
#include <xkrnl/kernel.h>

#include <cstdint>
#include <memory>
#include <set>
#include <string>

#include "cli.h"
#include "render_loop.h"
#include "scene_signature.h"
#include "thread_census.h"

namespace host {

// Spec M18-D4.11 (--d3d-resident): registers the guest arena as rhi's resident memory and lets xd3d8's draws name quiet
// vertex buffers in it in place, with its log line; nothing when the option is off. Before CreateDevice.
void set_up_resident_vertices(const Options& o, const xkrnl::GuestArenaRange& arena);

// What the instruments set in the libraries before the guest starts (both boots call it after xd3d8::set_services):
// --d3d-discard's xd3d8::set_discard_recording, with its log line, and --frame-digest-log's file and
// xd3d8::set_frame_finished (spec M18-D10). False with `err` set when the digest log cannot be created.
bool set_up_measurements(const Options& o, std::string& err);

class RunMeasurements {
public:
    static constexpr uint64_t kAudioLineFrames = 600;   // spec M18-D10: the audio line every 600 frames and at exit
    static constexpr uint64_t kThreadLogFrames = 60;    // spec M18-D10: new threads looked for once a second

    // `queue` is the run's frame queue; it must outlive this object (both live until the process ends).
    RunMeasurements(const Options& o, const rhi::FrameQueue& queue);

    // The render loop's counters for the census (RenderLoopHooks::counters).
    RenderLoopCounters* counters() { return &counters_; }
    // From the render loop's frame_presented hook, on the render thread: `frames` presented so far, at `now_ns`.
    void frame_presented(uint64_t frames, uint64_t now_ns);
    // After the render loop returned, before the process ends: the lines of windows that never closed.
    void run_ended();

private:
    const rhi::FrameQueue& queue_;
    RenderLoopCounters counters_;
    CensusWindows census_;
    SceneWindows scenes_;
    bool phase_timers_;   // --game-phase-timers: log each window the game thread finished
    std::set<uint64_t> logged_threads_;   // the thread log's threads so far (thread_log_lines)
};

}  // namespace host
