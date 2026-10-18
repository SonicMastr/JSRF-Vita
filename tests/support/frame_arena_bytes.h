#pragma once
// The bytes of a frame's arena as a vector, for tests that compare or snapshot them: FrameList::arena() is a view into
// the recording's storage, which may be a block the FrameQueue lent it (spec M17-D5a), so keeping a view keeps no copy.
#include <rhi/rhi.h>

#include <cstdint>
#include <vector>

namespace test_support {
inline std::vector<uint8_t> arena_bytes(const rhi::FrameList& frame) {
    return std::vector<uint8_t>(frame.arena().begin(), frame.arena().end());
}
}  // namespace test_support
