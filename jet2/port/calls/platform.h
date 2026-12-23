// What the call engine needs of the system (spec M30-D3, D9), as gxm/render_platform.h does for the renderer:
// platform_vita.cpp on the Vita, platform_std.cpp on a PC and in the tests.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <memory>

#include "../gxm/wake.h"

namespace jet2::calls {

struct StackBounds {
    uintptr_t low;
    size_t bytes;
};

struct Platform {
    virtual ~Platform() = default;
    virtual std::unique_ptr<gxm::WakeSignal> make_wake_signal(const char* name) = 0;   // null when it cannot
    virtual bool start_thread(void (*entry)(void*), void* argument) = 0;               // the device thread
    virtual void join_thread() = 0;
    virtual StackBounds current_stack() = 0;            // of the calling thread
    virtual bool fourth_core() = 0;                     // thread mode needs it (spec M30-D9)
    virtual uint32_t float_control() = 0;               // the calling thread's FPSCR; 0 on a PC
    virtual void set_float_control(uint32_t value) = 0;
    virtual uint64_t now_us() = 0;
    virtual void log(const char* line) = 0;
};

Platform& vita_platform();   // platform_vita.cpp, the Vita's

}  // namespace jet2::calls
