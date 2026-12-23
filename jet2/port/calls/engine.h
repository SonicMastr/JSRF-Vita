// The call engine (spec M30): how the game thread's Direct3D calls reach Jet2's device layer. inline: at once, on the
// game thread; thread: recorded into a ring that a device thread plays; check: as inline, and it looks for memory that
// a later replay would have read changed.
#pragma once

#include <stdint.h>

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

// What went through the engine since start(). The game thread's.
struct Counters {
    uint64_t state_words = 0, state_word_runs = 0, contexts = 0;
    uint64_t check_differences = 0;   // check mode: ranges a draw read that changed before the next waiting point
};
const Counters& counters();

}  // namespace jet2::calls
