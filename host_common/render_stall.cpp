#include "render_stall.h"

#include <rhi/arena_stats.h>

#include <utility>

#include "render_loop.h"

namespace host {

std::function<void(uint64_t, uint64_t)> make_frame_executed_hook(std::optional<RenderStall> stall,
                                                                 RenderStallHooks hooks) {
    return [stall, hooks = std::move(hooks), stalled = false](uint64_t frame_number, uint64_t execute_ns) mutable {
        const bool stall_here = stall && !stalled && stall->frame == frame_number;
        if (!stall_here && execute_ns <= kSlowStepNs) return;
        const std::string frame = std::to_string(frame_number);
        auto report = [&](const char* phase) {
            if (hooks.log) hooks.log(std::string(phase) + " at frame " + frame + ": " + rhi::format_arena_stats(rhi::arena_stats()));
            if (hooks.log_heap) hooks.log_heap(phase);
        };
        if (stall_here) {
            stalled = true;
            report("render stall begins");
            if (hooks.sleep) hooks.sleep(stall->milliseconds);
            report("render stall ends");
        } else {
            report("slow execute ended");
        }
    };
}

}  // namespace host
