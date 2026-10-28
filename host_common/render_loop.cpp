#include "render_loop.h"

#include <algorithm>
#include <deque>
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
    // Executed recordings whose arena the GPU may still read, oldest first, with their fences (spec M17-D5a item 4).
    struct Parked {
        rhi::FrameList frame;
        uint32_t fence;
    };
    std::deque<Parked> parked;
    const auto recycle = [&](rhi::FrameList&& frame) {
        const uint64_t number = frame.frame_number();
        queue.recycle_frame(std::move(frame));
        if (hooks.frame_recycled) hooks.frame_recycled(number);
    };
    // Returns every parked recording whose fence passed, oldest first, and how many. Fences are scene serials in
    // submission order, so the first that has not passed ends the walk. Never waits.
    const auto recycle_passed = [&] {
        size_t returned = 0;
        while (!parked.empty() && backend.arena_fence_passed(parked.front().fence)) {
            recycle(std::move(parked.front().frame));
            parked.pop_front();
            ++returned;
        }
        return returned;
    };
    for (;;) {
        recycle_passed();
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
        if (hooks.idle) hooks.idle(hooks.now_ns());
        const uint64_t now = hooks.now_ns();
        const uint64_t deadline_now = hooks.deadline_now_ns ? hooks.deadline_now_ns() : now;
        if (deadline_ns != 0 && deadline_now >= deadline_ns) {
            result.end = LoopEnd::RunForElapsed;
            return result;
        }
        rhi::FrameList frame;
        // A timed wait that returns early (timeout or spurious wake-up) just starts the next turn: events are pumped
        // again and the exit and deadline checks run again. With recordings parked the loop does not wait for a frame:
        // the game thread may be waiting for one of them.
        if (!queue.pop_wait(frame, parked.empty() ? kFrameWaitNs : 0)) {
            // Nothing to execute. Return what passed while this turn pumped events (it may be what the game thread
            // waits for); if nothing did, wait for the newest parked fence, the newest scene submitted (M17-D2), which
            // frees every parked recording, and return them. The queue's lock is not held here.
            if (!parked.empty() && recycle_passed() == 0) {
                const uint64_t wait_start = hooks.now_ns();
                backend.wait_arena_fence(parked.back().fence);
                const uint64_t waited = hooks.now_ns() - wait_start;
                result.fence_wait_ns += waited;
                ++result.fence_waits;
                // The census's render-thread idle time (spec M18-D1): waiting for the GPU with nothing to execute.
                if (hooks.counters) {
                    hooks.counters->fence_idle_ns += waited;
                    ++hooks.counters->fence_idle_waits;
                }
                recycle_passed();
            }
            continue;
        }
        const uint64_t execute_start = hooks.now_ns();
        if (!backend.execute(frame, result.error)) {
            result.end = LoopEnd::BackendFailed;
            return result;
        }
        last_frame_number = frame.frame_number();
        const uint64_t execute_end = hooks.now_ns();
        report_if_slow(hooks, "execute", execute_start, execute_end, last_frame_number);
        if (hooks.frame_executed) hooks.frame_executed(last_frame_number, execute_end - execute_start);
        if (const uint32_t fence = backend.arena_fence()) {
            parked.push_back(Parked{std::move(frame), fence});
            // From now until it is recycled, a game thread waiting for this recording waits for the GPU (spec M18-D1).
            queue.note_parked();
            ++result.recordings_parked;
            result.parked_peak = std::max<uint64_t>(result.parked_peak, parked.size());
        } else {
            recycle(std::move(frame));
        }
        ++result.frames;
        if (hooks.frame_presented) hooks.frame_presented(result.frames, hooks.now_ns());
    }
}

}  // namespace host
