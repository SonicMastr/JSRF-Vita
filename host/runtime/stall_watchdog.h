#pragma once
// The normal-mode stall watchdog (spec M8-D4). A run that stops presenting frames while the process lives (the title
// stall of docs/superpowers/notes/2026-10-06-title-stall.md) leaves no evidence on its own. A host thread looks at the
// presented-frame count every second; after kStallLimitNs with no new frame it logs one Error line and writes a
// minidump with every thread's stack next to the log, once per stall. Deterministic mode has the run token's own
// watchdog (spec M4b-D10) and does not start this one.
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

namespace host::runtime {

constexpr uint64_t kStallLimitNs = 15'000'000'000;   // spec M8-D4: loads present frames, so 15 s is a stall
constexpr uint64_t kStallPollNs = 1'000'000'000;

// The decision alone, so it can be tested without threads.
class StallLogic {
public:
    explicit StallLogic(uint64_t limit_ns = kStallLimitNs) : limit_ns_(limit_ns) {}
    // `frames` is the count of presented frames so far. True once when `limit_ns` passes with no new frame; a new
    // frame re-arms it. Nothing counts before the first frame: the boot creates the window and the device first.
    bool stalled(uint64_t frames, uint64_t now_ns);

private:
    uint64_t limit_ns_;
    uint64_t last_frames_ = 0;
    uint64_t since_ns_ = 0;
    bool reported_ = false;
};

// "stall: no frame presented for <s> s after frame <n>; minidump <path>".
std::string format_stall_line(uint64_t last_frame, uint64_t seconds, const std::string& dump);

// Starts the watchdog's host thread; it runs until the process ends. `frames` returns the presented-frame count (any
// thread may call it); dumps go to `dump_dir`/jsrf-stall-<process id>-<n>.dmp.
void start_stall_watchdog(std::function<uint64_t()> frames, std::filesystem::path dump_dir);

}  // namespace host::runtime
