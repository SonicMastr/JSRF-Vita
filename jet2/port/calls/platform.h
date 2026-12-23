// What the call engine needs of the system (spec M30-D3, D9), as gxm/render_platform.h does for the renderer:
// platform_vita.cpp on the Vita, platform_std.cpp on a PC and in the tests.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace jet2::calls {

struct StackBounds {
    uintptr_t low;
    size_t bytes;
};

struct Platform {
    virtual ~Platform() = default;
    virtual StackBounds current_stack() = 0;   // of the calling thread
    virtual void log(const char* line) = 0;
};

}  // namespace jet2::calls
