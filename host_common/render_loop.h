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
    // Spec M17-D5a item 4: executed recordings held until the backend's arena fence passed, the most held at once, and
    // the waits for the newest fence when the queue had no frame to execute (time on now_ns's clock).
    uint64_t recordings_parked = 0;
    uint64_t parked_peak = 0;
    uint64_t fence_waits = 0;
    uint64_t fence_wait_ns = 0;
};

// The render thread's own waits that the thread census reads (spec M18-D1), beside the FrameQueue's pop waits
// (rhi::FrameQueue::wait_stats): the waits for a parked recording's GPU fence while the queue had no frame to execute,
// the render thread idle on the GPU. Only M17-D5a's parking waits for a fence outside execute(), so until it lands
// nothing adds to them; where it waits for the newest parked fence, it adds that wait here. Written and read on the
// render thread only.
struct RenderLoopCounters {
    uint64_t fence_idle_waits = 0;
    uint64_t fence_idle_ns = 0;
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
    // After a frame's storage went back to the queue: at once after its execute, or later when the backend's arena
    // fence passed (spec M17-D5a). May be empty.
    std::function<void(uint64_t frame_number)> frame_recycled;
    // Spec M19-D15 part 2: on every turn of the loop, after the exit check, whether or not a frame is waiting: the loop wakes about
    // every frame time even when the game is stuck, so this is where a watch on the game's progress runs (pacing/stall_watch.h).
    // May be empty.
    std::function<void(uint64_t now_ns)> idle;
    // Where the loop counts the waits the census reads (RenderLoopCounters); may be null.
    RenderLoopCounters* counters = nullptr;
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

// Recycling (spec M17-D5a item 4): after a frame executed, the backend's arena_fence() says whether the GPU still reads
// its arena. Fence 0: the recording goes back to the queue at once. Otherwise it is parked, oldest first, and every
// parked recording whose fence passed goes back at the top of each turn, without waiting. When the queue has no frame
// to execute and recordings are parked, those whose fence passed go back; if none did, the loop waits for the NEWEST
// parked fence (the newest scene submitted, M17-D2) and returns what passed. No wait happens under the queue's lock. A
// frame the queue drops was never executed, so FrameQueue::push recycles it at once.
//
// deadline_ns: the now_ns() value at which to stop with RunForElapsed; 0 means no deadline.
LoopResult run_render_loop(rhi::Backend& backend, rhi::FrameQueue& queue, const RenderLoopHooks& hooks,
                           uint64_t deadline_ns);

}  // namespace host
