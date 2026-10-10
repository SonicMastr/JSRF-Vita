#pragma once
// The FrameList recorded between two Swaps (spec M3b §4.3 Clears, §4.6), on the game's thread. It replaces M3a's
// Device::frame_clear: clears and draws are commands inside the frame's one back-buffer pass, in the game's order.
#include <rhi/rhi.h>

namespace xd3d8::detail {

// The frame being recorded. The first call after a Swap begins it: BeginFrame (numbered as the frame the next Swap
// presents) and one BeginPass, on the bound render target, that clears nothing.
rhi::FrameList& frame();

// Cleared storage from the render queue, acquired when recording starts rather
// than at Swap so buffers completed during intervening guest work can be reused.
rhi::FrameList acquire_recording_frame();

// For SetRenderTarget: when a frame is being recorded and the bound targets now name another rhi target, ends the open
// pass and begins one (clearing nothing) on the new target (spec M8-D3).
void retarget();

// A new rhi texture id from the device's texture cache: render targets share its id space, so no id is used twice.
rhi::TextureId new_texture_id();

// For Swap: ends the pass, presents, and hands the finished frame over. The next frame() begins a new one. A Swap with
// nothing recorded still presents a frame.
rhi::FrameList finish_frame();

}  // namespace xd3d8::detail
