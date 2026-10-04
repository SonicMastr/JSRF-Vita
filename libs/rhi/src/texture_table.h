#pragma once
// The texture checks that need earlier frames (spec M3b §4.2, §4.6). validate() sees one frame; whether an id exists,
// and whether an update fits its level, depend on what earlier frames created. Both backends run this before they
// execute a frame, so they refuse the same frames with the same messages.
#include <string>

#include "rhi/rhi.h"

namespace rhi::detail {

// Walks `frame` in command order: CreateTexture adds an id (one never seen before), DestroyTexture removes a live one,
// an UpdateTexture must name a live id and an existing mip level and carry exactly texture_level_size() bytes, and
// every texture a Draw binds must be live at that point. Returns "" and updates `table`, or the first problem and
// leaves `table` unchanged.
std::string apply_texture_commands(const FrameList& frame, TextureTable& table);

}  // namespace rhi::detail
