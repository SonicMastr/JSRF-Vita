#pragma once
// What creating the textures cost, by part, on the thread that creates them (the game blocks while it does), for a log
// line of each second with creations: GxmDevice::CreateTexture times its parts and jet2/port/device's edit of
// host/textures.cpp the unswizzle and convert before it. Nothing is timed or written while nothing is created.
#include <cstddef>
#include <cstdint>

namespace jet2::gxm {

// Microseconds of the monotonic clock.
uint64_t create_clock_us();

struct CreateTimes {
    // Since the last line: the textures made from data, and the microseconds of their parts.
    uint32_t textures = 0;
    uint64_t convert_us = 0;   // Jet2's Create before CreateTexture: unswizzle and convert
    uint64_t alpha_us = 0;     // the alpha scan and the alpha grid
    uint64_t staging_us = 0;   // the copy into staging memory and its record
    uint64_t rest_us = 0;      // the rest of CreateTexture: storage, bookkeeping

    // Writes the line of what was created since the last one and starts the counts again; false, and no line, where
    // no texture was made.
    bool report(char* line, size_t size);
};

// The device's counts: the textures are made on one thread.
CreateTimes& create_times();

}  // namespace jet2::gxm
