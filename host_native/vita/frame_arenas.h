#pragma once
// The PS Vita host's frame arenas (spec M17-D5a item 1; host_common/frame_arena_plan.h decides them). Vita only.
#include <rhi/rhi.h>

#include <string>
#include <vector>

#include "frame_arena_plan.h"

namespace host::native_host::vita {

// Allocates `plan.blocks` memblocks of `plan.block_bytes` (USER_RW_UNCACHE when plan.uncached, else cached USER_RW),
// zeroes each guard page once and returns the blocks, never to be freed, for rhi::FrameReservation::blocks (and, under
// gxm, rhi::GpuOptions::frame_arenas). Logs "Vita frame arenas: <n> x <bytes> bytes <type> (arena <a>, guard <g>)".
// Called at boot before the frame queue exists and before any guest thread starts. False with `err` naming the block
// and the kernel's code when one cannot be allocated.
bool allocate_frame_arenas(const host::FrameArenaPlan& plan, std::vector<rhi::ArenaBlock>& blocks, std::string& err);

}  // namespace host::native_host::vita
