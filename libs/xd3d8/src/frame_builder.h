#pragma once
// The FrameList recorded between two Swaps (spec M3b §4.3 Clears, §4.6), on the game's thread. It replaces M3a's
// Device::frame_clear: clears and draws are commands inside the frame's one back-buffer pass, in the game's order.
#include <rhi/rhi.h>

namespace xd3d8::detail {

// The frame being recorded. The first call after a Swap begins it: BeginFrame (numbered as the frame the next Swap
// presents) and one BeginPass on the back buffer that clears nothing.
rhi::FrameList& frame();

// For Swap: ends the pass, presents, and hands the finished frame over. The next frame() begins a new one. A Swap with
// nothing recorded still presents a frame.
rhi::FrameList finish_frame();

}  // namespace xd3d8::detail
