#pragma once
// The render loop's frame_executed hook, shared by both hosts: the --render-stall developer option and the arena
// counters' log lines after a slow execute (docs/superpowers/notes/2026-10-17-arena-fragmentation.md).
#include <cstdint>
#include <functional>
#include <optional>
#include <string>

#include "cli.h"

namespace host {

struct RenderStallHooks {
    // Writes one log line.
    std::function<void(const std::string& line)> log;
    // Sleeps for the given time on the render thread; tests pass a fake.
    std::function<void(uint32_t milliseconds)> sleep;
    // Logs the allocator's state (the Vita logs newlib's mallinfo). May be empty.
    std::function<void(const char* phase)> log_heap;
};

// The hook for RenderLoopHooks::frame_executed. When `stall` names the executed frame, it logs the arena counters,
// holds the frame for the stall's time and logs the counters again. A frame whose execute took longer than
// kSlowStepNs (a probe written to a memory card) gets the same two log lines without the sleep, so a run that stalls
// by itself reports what the stall cost.
std::function<void(uint64_t frame_number, uint64_t execute_ns)> make_frame_executed_hook(
    std::optional<RenderStall> stall, RenderStallHooks hooks);

}  // namespace host
