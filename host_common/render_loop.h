#pragma once
// The main thread's loop (spec M3a §4.5): pump window events, execute the frames the game's D3D thread hands over,
// and stop when the guest stops, the window is closed, --run-for's deadline passes, or the backend fails.
#include <rhi/rhi.h>
#include <xkrnl/kernel.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>

namespace host {

enum class LoopEnd { GuestStopped, WindowClosed, RunForElapsed, BackendFailed };

struct LoopResult {
    LoopEnd end = LoopEnd::GuestStopped;
    xkrnl::ExitReason reason = xkrnl::ExitReason::AllThreadsExited;   // set for GuestStopped
    uint64_t frames = 0;                                              // frames executed
    std::string error;                                                // set for BackendFailed
};

// What the loop needs from outside, so tests can drive it with fakes.
struct RenderLoopHooks {
    std::function<bool()> pump_events;                                // false once the window was closed
    std::function<std::optional<xkrnl::ExitReason>()> poll_exit;      // the guest's exit request, if any
    std::function<uint64_t()> now_ns;                                 // monotonic host time
    std::function<void(uint64_t frames, uint64_t now_ns)> frame_presented;   // may be empty
    std::function<void(const std::string& line)> warn;                       // slow-step lines; may be empty
    // After a frame executed, before its storage is recycled: the frame's number and how long execute took. The frame
    // is still held, as it is while a probe is written; the --render-stall developer option sleeps here, and the
    // hosts log the arena counters after a slow execute. May be empty.
    std::function<void(uint64_t frame_number, uint64_t execute_ns)> frame_executed;
    // The clock --run-for's deadline is counted on; empty: now_ns. Deterministic mode passes the kernel's virtual
    // time (plan ruling R10).
    std::function<uint64_t()> deadline_now_ns;
};

// How long one turn of the loop waits for a frame before pumping events again: about one 60 Hz frame, so the
// window answers within a frame even while the game is loading and presents nothing.
constexpr uint64_t kFrameWaitNs = 16'000'000;

// A main-thread step longer than this is reported through hooks.warn, once per occurrence:
// "render: event pump took <ms> ms at frame <n>" or "render: execute took <ms> ms at frame <n>". execute includes the
// backend's wait for a swapchain image. <n> is the frame executed (for the pump: the last frame executed, 0 before the
// first). It names one-time stalls, such as GPU object creation at the title's first frame (facts §10.1), which
// otherwise show only as dropped frames in the pacing line.
constexpr uint64_t kSlowStepNs = 100'000'000;

// deadline_ns: the now_ns() value at which to stop with RunForElapsed; 0 means no deadline.
LoopResult run_render_loop(rhi::Backend& backend, rhi::FrameQueue& queue, const RenderLoopHooks& hooks,
                           uint64_t deadline_ns);

}  // namespace host
