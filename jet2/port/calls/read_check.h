// check mode (spec M30-D10): the memory that draws read and that a later replay would have to find unchanged. Each
// range is hashed when a draw reads it and again at the next waiting point, where the game may change memory. The game
// thread's.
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
    // Hashes every noted range again and forgets them all. Answers how many changed, and logs each caller's first.
    uint32_t check(Platform& platform);
    void clear();   // as the engine starts

private:
    struct Range {
        const void* memory;
        size_t bytes;
        uint64_t hash;
        const void* caller;
        uint32_t draw;
    };
    std::vector<Range> ranges_;
    std::vector<const void*> logged_callers_;
};

}  // namespace jet2::calls
