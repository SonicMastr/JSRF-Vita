#pragma once
// The arena ranges a frame's draws read as vertices or indices (spec M3b §4.2, plan ruling R3). Both GPU backends upload
// only these to their vertex and index buffer, at their arena offsets, and leave the texture bytes between them out.
#include <vector>

#include "rhi/rhi.h"

namespace rhi::detail {

// The ranges `frame`'s draws read as vertices or indices, sorted by offset and merged where they overlap or are apart by
// no more than the arena's 4-byte alignment padding (FrameList::append). Texture bytes between them are left out: at
// the title's texture-load frame they are 11.9 MB of a 17.8 MB arena (facts §10.1).
std::vector<ArenaRange> vertex_index_runs(const FrameList& frame);

}  // namespace rhi::detail
