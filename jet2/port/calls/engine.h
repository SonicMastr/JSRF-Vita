// The call engine (spec M30): how the game thread's Direct3D calls reach Jet2's device layer. inline: at once, on the
// game thread; thread: recorded into a ring that a device thread plays; check: as inline, and it looks for memory that
// a later replay would have read changed.
#pragma once

#include <stdint.h>

#include <vector>

namespace jet2::calls {

enum class Mode { Inline, Thread, Check };

struct Options {
    Mode mode = Mode::Inline;
    uint32_t ring_bytes = 128 * 1024;
};

struct Platform;   // platform.h

// The calling thread is the game thread. Before its first Direct3D call.
void start(const Options& options, Platform* platform);
// Ends the device thread (tests, and the process's end). Calls made after it run as before start().
void stop();
Mode mode();

// What went through the engine since start() (spec M30-D12). The game thread counts; counters() adds the ring's full
// waits and the device thread's busy time.
struct Counters {
    uint64_t records = 0, record_bytes = 0;   // written into the ring
    uint64_t state_words = 0, state_word_runs = 0, contexts = 0;
    std::vector<uint64_t> waits;              // calls of each waiting entry, by its index
    uint64_t waiting_us = 0;                  // waited in them for the device thread
    uint64_t announcements_waited = 0;        // announcements that had to wait
    uint64_t announcement_us = 0;             // and how long they did
    uint64_t ring_full_waits = 0;
    uint32_t device_busy_us = 0;              // the device thread's time with records to play; wraps
    uint64_t check_differences = 0;           // check mode: ranges a draw read that changed before the next waiting point
};
const Counters& counters();

// Once a frame on the game thread: every two seconds, one line of the counts of the frames since the last line,
// through the platform's log.
void frame_end();

}  // namespace jet2::calls
