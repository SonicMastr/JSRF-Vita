// The lines of counts that frame_end() logs every two seconds (spec M30-D12).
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

// The line of the records by type for the same `frames` frames, logged with JET2_CALL_TYPES=1: the records a frame of
// every type written in them, the most frequent first and ties in the order of the types; "none" when there were none.
std::string records_by_type_line(const Counters& now, const Counters& before, uint32_t frames);

}  // namespace jet2::calls
