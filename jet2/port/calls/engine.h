// The call engine (spec M30): how the game thread's Direct3D calls reach Jet2's device layer. inline: at once, on the
// game thread; thread: recorded into a ring that a device thread plays; check: as inline, and it looks for memory that
// a later replay would have read changed.
#pragma once

#include <stdint.h>

#include <array>
#include <vector>

#include "records.h"

namespace jet2::calls {

enum class Mode { Inline, Thread, Check };

struct Options {
    Mode mode = Mode::Thread;   // the product's mode; without the fourth core it runs as inline (engine.cpp)
    uint32_t ring_bytes = 512 * 1024;   // the records of two frames (spec M30-D20)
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
    std::array<uint32_t, kRecordTypeCount> records_by_type{};   // by RecordType; wraps, so only differences are used
    uint64_t state_words = 0, state_word_runs = 0, contexts = 0;
    std::vector<uint64_t> waits;              // calls of each waiting entry, by its index
    uint64_t waiting_us = 0;                  // waited in them for the device thread
    uint64_t frame_waits = 0;                 // frames in flight whose Swap waited for the frame before (spec M30-D20)
    uint64_t frame_wait_us = 0;               // and how long they did
    uint64_t announcements_waited = 0;        // announcements that had to wait
    uint64_t announcement_us = 0;             // and how long they did
    uint64_t ring_full_waits = 0;
    uint32_t device_busy_us = 0;              // the device thread's time with records to play; wraps
    uint64_t check_differences = 0;           // check mode: ranges a draw read that changed before the next waiting point
    uint64_t dynamic_locks = 0;               // locks of dynamic buffers, answered without a wait (spec M30-D13)
    uint64_t copied_draws = 0, copied_bytes = 0;   // draws made with a copy of their vertices, and the bytes copied
    uint64_t reference_draws = 0;             // draws from a dynamic buffer that could not carry them: each one waits
    uint64_t answers_differing = 0;           // check mode: split entries whose answer was not Jet2's (spec M30-D16)
};
const Counters& counters();

// Once a frame on the game thread: every two seconds, one line of the counts of the frames since the last line,
// through the platform's log.
void frame_end();

}  // namespace jet2::calls
