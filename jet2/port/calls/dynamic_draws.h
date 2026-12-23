// The two pure steps of an indexed draw from a dynamic buffer (spec M30-D13): which vertices it reads, and its indices
// counted from the first of them, as Jet2's DrawIndices counts them from the lowest.
#pragma once

#include <stdint.h>

namespace jet2::calls {

struct IndexRange {
    uint32_t lowest, highest;
};

// The lowest and the highest of `count` indices; count is at least 1.
inline IndexRange index_range(const uint16_t* indices, uint32_t count) {
    IndexRange range{indices[0], indices[0]};
    for (uint32_t i = 1; i < count; i++) {
        if (indices[i] < range.lowest) range.lowest = indices[i];
        if (indices[i] > range.highest) range.highest = indices[i];
    }
    return range;
}

// The indices less `lowest`, their lowest: they count from the first vertex of the copy. count is at least 1.
inline void rebase_indices(const uint16_t* indices, uint32_t count, uint32_t lowest, uint16_t* out) {
    for (uint32_t i = 0; i < count; i++) out[i] = static_cast<uint16_t>(indices[i] - lowest);
}

}  // namespace jet2::calls
