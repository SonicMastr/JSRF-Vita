// check mode (spec M30-D10, D22): the memory that draws read and that a later replay would have to find unchanged.
// Each range is hashed when a draw reads it and again where thread mode has played it: at a waiting point, or at the
// Swap after its frame's own (a frame is played as late as during the next one). The game thread's.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <vector>

#include "platform.h"

namespace jet2::calls {

class ReadCheck {
public:
    // A draw read these bytes. `draw` numbers the draw: the same range is noted once a draw.
    void note(const void* memory, size_t bytes, uint32_t draw, const void* caller);
    // A waiting point: hashes every noted range again and forgets them all. Answers how many changed, and logs each
    // caller's first.
    uint32_t check(Platform& platform);
    // A frame's end: as check(), but for the ranges of the frame before the one that ends; this frame's are kept for
    // the next end.
    uint32_t end_frame(Platform& platform);
    void clear();   // as the engine starts

private:
    struct Range {
        const void* memory;
        size_t bytes;
        uint64_t hash;
        const void* caller;
        uint32_t draw;
    };
    uint32_t check_and_forget(std::vector<Range>& ranges, Platform& platform);

    std::vector<Range> frame_;          // read since the last Swap
    std::vector<Range> frame_before_;   // read in the frame before that
    std::vector<const void*> logged_callers_;
};

}  // namespace jet2::calls
