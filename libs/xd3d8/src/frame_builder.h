#pragma once
// The frame between two Swaps (spec M3b §4.3 Clears, §4.6), as the front sees it (spec M18-D4.1): the front decides when
// a frame opens and which target each pass draws to, and sends the frame packets; the back records them
// (xd3d8_back/back_recorder.h). Clears and draws are commands inside the frame's passes, in the game's order.
#include <rhi/rhi.h>

#include "device.h"

namespace xd3d8::detail {

// Opens the frame if none is open: OpenFrame (numbered as the frame the next Swap presents), the targets' textures the
// bound render target needs, and one BeginPass on it that clears nothing. Called wherever today's code first called
// frame() in a call, so a frame opens at exactly the same points.
void ensure_frame();

// The frame being recorded, opened by ensure_frame() if needed: the back's recording, read and written directly. For the
// draws that are still produced in one piece (plan Task T2.4) and for the tests, in `inline` mode only.
rhi::FrameList& frame();

// For SetRenderTarget: when a frame is being recorded and the bound targets now name another rhi target, ends the open
// pass and begins one (clearing nothing) on the new target (spec M8-D3).
void retarget();

// A new rhi texture id from the device's texture cache: render targets share its id space, so no id is used twice.
rhi::TextureId new_texture_id();

// Ends the frame for Swap: ensure_frame(), so a Swap with nothing recorded still presents a frame, and the next
// ensure_frame() opens a new one. Swap then sends the Present packet with the frame's number.
void end_frame();

// End_frame, then the back's finish without handing the frame over: the finished frame, for the tests.
rhi::FrameList finish_frame();

}  // namespace xd3d8::detail
