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

// Since the last line: the meshes kept, and the microseconds of their parts.
struct GeometryTimes {
    uint32_t meshes = 0;
    uint64_t scan_us = 0;      // the scans on the device thread (none while the scan thread takes them)
    uint64_t staging_us = 0;   // the copy into staging memory and its record
    uint64_t rest_us = 0;      // the rest of CreateGeometry

    bool report(char* line, size_t size);   // as CreateTimes::report
};

// Since the last line: the shaders met for the first time, and the microseconds of their parts. Nothing is compiled:
// Jet2 writes a shader's source, and it is found in the bank by that text.
struct ShaderTimes {
    uint32_t shaders = 0;
    uint64_t source_us = 0;    // Jet2 writing the source (host/shaders.cpp)
    uint64_t find_us = 0;      // the source's hash and the bank
    uint64_t facts_us = 0;     // what is read off the source: alpha, the position's form, the constants' rows
    uint64_t rest_us = 0;      // the rest of CreateShader

    bool report(char* line, size_t size);   // as CreateTimes::report
};

ShaderTimes& shader_times();   // as create_times()

// Since the last line: the scan thread's work (scan_queue.h).
struct ScanTimes {
    uint32_t jobs = 0;          // results taken back
    uint64_t bytes = 0;         // of their staging blocks
    uint64_t us = 0;            // of the scans
    uint32_t most_frames = 0;   // the longest wait from a creation to its publication
    uint32_t at_once = 0;       // creations scanned on the device thread, past the byte limit

    bool report(char* line, size_t size);   // false, and no line, where there was neither
};

}  // namespace jet2::gxm
