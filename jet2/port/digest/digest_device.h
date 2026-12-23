// The frame digest (docs/superpowers/specs/2026-12-23-m30-device-thread-design.md section 4): a gpu::Device put round
// the renderer. It passes every call on unchanged and, for the frames of a window of the game's ticks, logs one line
// with a hash of everything the device layer handed the renderer. Two runs that log the same lines drew the same frames.
#pragma once

#include <functional>
#include <string>

#include "gpu.h"

namespace jet2::digest {

struct Window {
    unsigned long first = 0, last = 0;  // ticks, both included
};

// "2400-3400"; false for anything else, and `out` is then left alone.
bool parse_window(const char* text, Window& out);

using TickFn = std::function<unsigned long()>;       // the ticks of the game's logic so far
using LogFn = std::function<void(const std::string&)>;  // one line of the log

// Takes over `inner` (deletes it in its destructor). Never null.
gpu::Device* wrap(gpu::Device* inner, Window window, TickFn tick, LogFn log);

}  // namespace jet2::digest
