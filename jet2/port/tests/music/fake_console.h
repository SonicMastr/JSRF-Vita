// The console CRI's ADX library runs on, faked for a test: a virtual clock, files read with overlapped I/O whose
// completion runs in an alertable wait (the port's platform does the same, platform/src/overlapped.cpp and wait.cpp),
// and DirectSound streaming buffers whose play cursor moves with the clock, as the port's mixer moves it.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace fake {

void add_file(const std::string &name, std::vector<uint8_t> bytes);

// Two threads, as the game has them: the game's (the test) and CRI's vsync thread, which runs the server at every
// vblank the game gives it: at a vblank that passes while the game waits or works, unless the game holds a critical
// section, then as soon as it leaves it. Reads complete only for the thread that asked (an APC).
void set_server(void (*server)());
// How long opening a file and asking its size take.
void set_open_latency(int64_t most_us);
int64_t now_us();
// Moves the clock on; the sound buffers play through the time that passes.
void advance_to(int64_t us);

// How long a read takes from ReadFileEx to its completion, drawn per read between the two.
void set_read_latency(int64_t least_us, int64_t most_us);
// The mixer stands still (a busy core): no cursor moves until this time.
void stall_mixer_until(int64_t us);

struct SoundCounts {
    uint64_t played = 0;  // frames the cursors passed
    uint64_t stale = 0;   // of those, frames not written since the cursor last passed them: the fragment repeats
};
SoundCounts sound_counts();
uint64_t reads_done();
// What the port's code said to the log (HostLogLine), and when.
struct LogLine {
    int64_t at;
    std::string text;
};
const std::vector<LogLine> &log_lines();
void seed(uint32_t value);
uint32_t random_below(uint32_t n);

}  // namespace fake
