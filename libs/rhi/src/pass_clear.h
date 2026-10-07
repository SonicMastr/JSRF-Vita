#pragma once
// What a pass begin or a Clear really clears (spec M3b §4.2, M8-D3), for both GPU backends. A new texture's contents are
// undefined (SDL_CreateGPUTexture; glTexImage2D without data), so while an attachment has never been written, what the
// pass would keep of it is cleared instead: colour to opaque black, depth to 1 and stencil to 0. Each attachment has
// its own flag, so a color target that already holds an image keeps it when it meets a new depth texture; the back
// buffer passes one flag for both.
#include "rhi/rhi.h"

namespace rhi::detail {

// `clear` widened by that rule. Sets both flags: after the pass begins, both attachments hold defined contents.
ClearOp first_use_clear(const ClearOp& clear, bool& color_written, bool& depth_written);

}  // namespace rhi::detail
