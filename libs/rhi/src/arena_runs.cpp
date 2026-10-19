#include "arena_runs.h"

#include <algorithm>

namespace rhi::detail {

std::vector<ArenaRange> vertex_index_runs(const FrameList& frame) {
    std::vector<ArenaRange> ranges;
    for (const DrawCall& d : frame.draws()) {
        if (d.vertices.size != 0 && !d.vertices.resident) ranges.push_back(d.vertices);   // resident: not in the arena
        if (d.indices.size != 0) ranges.push_back(d.indices);
    }
    std::sort(ranges.begin(), ranges.end(),
              [](const ArenaRange& a, const ArenaRange& b) { return a.offset < b.offset; });
    constexpr uint32_t kAlignmentPadding = 3;   // FrameList::append starts each range at a 4-byte boundary
    std::vector<ArenaRange> runs;
    for (const ArenaRange& r : ranges) {
        if (!runs.empty()) {
            ArenaRange& last = runs.back();
            const uint32_t last_end = last.offset + last.size;
            if (r.offset <= last_end + kAlignmentPadding) {
                last.size = std::max(last_end, r.offset + r.size) - last.offset;
                continue;
            }
        }
        runs.push_back(r);
    }
    return runs;
}

}  // namespace rhi::detail
