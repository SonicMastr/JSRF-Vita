// The line of counts that frame_end() logs every two seconds (spec M30-D12).
#pragma once

#include <stdint.h>

#include <string>

#include "engine.h"

namespace jet2::calls {

// The line for the `frames` frames since `before` was taken: averages a frame, the full-ring waits of those frames, the
// waiting entries called in them (the most often first, eight at most), check mode's differences since start(), the
// dynamic locks, the copied draws and the dynamic draws made by reference (each a wait) a frame, and the answers of
// split entries that differed from Jet2's since start().
std::string report_line(Mode mode, const Counters& now, const Counters& before, uint32_t frames,
                        const char* const* waiting_names);

}  // namespace jet2::calls
