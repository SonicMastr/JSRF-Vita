// What the game thread's half of the renderer counts, and the once-a-second log line made from it.
#pragma once

#include <cstdint>
#include <string>

namespace jet2::gxm {

// Totals since the device was made. All of the game thread's.
struct Stats {
    uint64_t frames = 0;            // presented
    uint64_t draws = 0;             // recorded
    uint64_t dropped_draws = 0;     // the frame's slots could not hold them
    uint64_t slot_bytes = 0;        // written to the frame slots
    uint64_t vertex_constant_bytes = 0, vertex_constant_blocks = 0;  // slot_bytes by kind (encode.h RecorderStats)
    uint64_t pixel_constant_bytes = 0, pixel_constant_blocks = 0;
    uint64_t stream_bytes = 0, stream_blocks = 0;
    uint64_t fill_slot_records = 0, fill_slot_bytes = 0;         // what the render thread fills (encode.h RecorderStats)
    uint64_t fill_constant_records = 0, fill_constant_rows = 0;
    uint64_t slot_overflows = 0;    // extra slots taken by frames that filled theirs
    uint64_t gpu_waits = 0;         // waits for the GPU to leave a slot
    uint64_t gpu_wait_ns = 0;
    uint64_t render_waits = 0;      // waits for the render thread: a full ring, a frame ahead, a drain
    uint64_t render_wait_ns = 0;
    uint64_t failed_creations = 0;  // textures and geometry refused or out of memory
    uint64_t bank_hits = 0;
    uint64_t bank_misses = 0;
};

Stats operator-(const Stats& now, const Stats& before);

// "gxm: ..." with per-frame averages of what happened in `delta` over `elapsed_ns`.
std::string stats_line(const Stats& delta, uint64_t elapsed_ns);

}  // namespace jet2::gxm
