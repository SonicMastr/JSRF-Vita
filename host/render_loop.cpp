#include "render_loop.h"

namespace host {

LoopResult run_render_loop(rhi::Backend& backend, rhi::FrameQueue& queue, const RenderLoopHooks& hooks,
                           uint64_t deadline_ns) {
    LoopResult result;
    for (;;) {
        if (!hooks.pump_events()) {
            result.end = LoopEnd::WindowClosed;
            return result;
        }
        if (const std::optional<xkrnl::ExitReason> reason = hooks.poll_exit()) {
            result.end = LoopEnd::GuestStopped;
            result.reason = *reason;
            return result;
        }
        const uint64_t now = hooks.now_ns();
        if (deadline_ns != 0 && now >= deadline_ns) {
            result.end = LoopEnd::RunForElapsed;
            return result;
        }
        rhi::FrameList frame;
        // A timed wait that returns early (timeout or spurious wake-up) just starts the next turn: events are pumped
        // again and the exit and deadline checks run again.
        if (!queue.pop_wait(frame, kFrameWaitNs)) continue;
        if (!backend.execute(frame, result.error)) {
            result.end = LoopEnd::BackendFailed;
            return result;
        }
        ++result.frames;
        if (hooks.frame_presented) hooks.frame_presented(result.frames, hooks.now_ns());
    }
}

}  // namespace host
