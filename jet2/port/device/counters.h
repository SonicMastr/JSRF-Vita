// What the device layer did and how long it took, printed once a second in one line with --device-timing.
//
// Times are taken without a clock read for every draw: one draw call in SAMPLE_EVERY is timed and its time scaled up,
// and the rare costly events (a hash, a host texture's creation) are timed every time and left out of the sampled time.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "prepare_parts.h"

namespace jet2::device {

constexpr uint32_t SAMPLE_EVERY = 16;   // a power of two

// Sums since the last line. The byte and draw counts are always kept (an addition each); the times only while timing.
struct Counters {
    uint32_t frames = 0, draws = 0, kept = 0, dropped = 0, unnoticed_geometry = 0, unnoticed_textures = 0;
    uint64_t vertex_bytes = 0, index_bytes = 0, texture_bytes = 0;   // hashed
    uint64_t verify_bytes = 0;                                       // of those, at a verification
    uint64_t verified_off_thread = 0;                                // bytes the worker hashed
    uint32_t suspects = 0, released = 0, queue_full = 0;             // the worker's (verifier.h)
    uint64_t attribute_bytes = 0;                                    // made by Fetch for draws not kept
    uint32_t sampled_draws = 0;
    uint64_t draw_us = 0, prepare_us = 0, fetch_us = 0;   // of the sampled draws, without hashing and creation
    uint64_t hash_us = 0, create_us = 0;                  // all of them
    PrepareCensus prepare_census;                         // the draws prepared and the parts made again

    // Call once a frame with the time in microseconds. True when a second has gone by: line then holds the report of
    // the frames since the last one, and the counts start again.
    bool end_frame(uint64_t now_us, char * line, size_t size);

private:
    uint64_t since_us_ = 0;
};

}  // namespace jet2::device
