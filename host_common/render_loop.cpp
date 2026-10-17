#include "render_loop.h"
#include <utility>

namespace host {
namespace {

// Calls hooks.warn when a step that started at `start_ns` and ended at `end_ns` took longer than kSlowStepNs.
void report_if_slow(const RenderLoopHooks& hooks, const char* step, uint64_t start_ns, uint64_t end_ns,
                    uint64_t frame_number) {
    const uint64_t took_ns = end_ns - start_ns;
    if (took_ns <= kSlowStepNs || !hooks.warn) return;
    hooks.warn("render: " + std::string(step) + " took " + std::to_string(took_ns / 1'000'000) + " ms at frame " +
               std::to_string(frame_number));
}

}  // namespace

LoopResult run_render_loop(rhi::Backend& backend, rhi::FrameQueue& queue, const RenderLoopHooks& hooks,
                           uint64_t deadline_ns) {
    // Native process exit bypasses stack destruction in the caller. Report
    // while the render-thread-owned backend and its logging sink still live.
    struct FinalStatistics {
        rhi::Backend& backend;
        ~FinalStatistics() { backend.report_statistics(); }
    } final_statistics{backend};
    LoopResult result;
    uint64_t last_frame_number = 0;   // of the last frame executed, for the slow-step lines
    for (;;) {
        const uint64_t pump_start = hooks.now_ns();
        const bool window_open = hooks.pump_events();
        report_if_slow(hooks, "event pump", pump_start, hooks.now_ns(), last_frame_number);
        if (!window_open) {
            result.end = LoopEnd::WindowClosed;
            return result;
        }
        if (const std::optional<xkrnl::ExitReason> reason = hooks.poll_exit()) {
            result.end = LoopEnd::GuestStopped;
            result.reason = *reason;
            return result;
        }
        const uint64_t now = hooks.now_ns();
        const uint64_t deadline_now = hooks.deadline_now_ns ? hooks.deadline_now_ns() : now;
        if (deadline_ns != 0 && deadline_now >= deadline_ns) {
            result.end = LoopEnd::RunForElapsed;
            return result;
        }
        rhi::FrameList frame;
        // A timed wait that returns early (timeout or spurious wake-up) just starts the next turn: events are pumped
        // again and the exit and deadline checks run again.
        if (!queue.pop_wait(frame, kFrameWaitNs)) continue;
        const uint64_t execute_start = hooks.now_ns();
        if (!backend.execute(frame, result.error)) {
            result.end = LoopEnd::BackendFailed;
            return result;
        }
        last_frame_number = frame.frame_number();
        const uint64_t execute_end = hooks.now_ns();
        report_if_slow(hooks, "execute", execute_start, execute_end, last_frame_number);
        if (hooks.frame_executed) hooks.frame_executed(last_frame_number, execute_end - execute_start);
        queue.recycle_frame(std::move(frame));
        ++result.frames;
        if (hooks.frame_presented) hooks.frame_presented(result.frames, hooks.now_ns());
    }
}

}  // namespace host
