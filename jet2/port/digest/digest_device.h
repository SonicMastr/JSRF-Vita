// The frame digest (docs/superpowers/specs/2026-12-23-m30-device-thread-design.md section 4): a gpu::Device put round
// the renderer. It passes every call on unchanged and, for the frames of a window of the game's ticks, logs one line
// with a hash of everything the device layer handed the renderer. Two runs that log the same lines drew the same frames.
//
// A line is "digest tick T frame F draws D hash H shape S constants C vertices V". H is of the three parts after it:
// S of what was drawn and how (the calls and their order, targets, textures, programs, states, sizes and counts, kept
// geometry), C of the bytes of the vertex and pixel constants, V of the vertex and index bytes sent with a draw. When
// two runs differ, the parts say in what.
//
// Detail: the first frame of the window with at least `detail_draws` draws is also logged draw by draw, eight lines
// with each following frame: "digest detail frame F draw N indices I shape S setup U vertices V pixel PP.. vertex
// VV..", the constants as two digits a register of sixteen bytes ("-" for none). Two runs' lines of the same draw then
// name the registers that differ. U is of the part of S that is neither geometry nor constants (targets, textures,
// programs, states): draws of one setup and the same constants differ only in their triangles.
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

// Takes over `inner` (deletes it in its destructor). Never null. detail_draws 0: no frame is logged draw by draw.
gpu::Device* wrap(gpu::Device* inner, Window window, TickFn tick, LogFn log, unsigned detail_draws = 0);

}  // namespace jet2::digest
