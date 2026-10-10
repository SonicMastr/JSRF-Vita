#pragma once
// The run token's watchdog (spec M4b-D10, amendment A2; plan ruling R11). A guest spin with no kernel call (risk
// M4b-R1) would hold the token forever and hang the run silently. A host thread checks every kWatchdogPollNs that the
// token made progress (a hand-off or a clock move) within kWatchdogLimitNs of host time; if not, it names the holder's
// instruction pointer and ends the process with exit code 4.
#include <xkrnl/kernel.h>

#include <cstdint>
#include <string>

#include "symbols/symbol_db.h"

namespace host::lockstep {

constexpr uint64_t kWatchdogLimitNs = 10'000'000'000;   // spec M4b-D10: 10 s
constexpr uint64_t kWatchdogPollNs = 250'000'000;

// The decision alone, so it can be tested without threads.
class WatchdogLogic {
public:
    explicit WatchdogLogic(uint64_t limit_ns = kWatchdogLimitNs) : limit_ns_(limit_ns) {}
    // True once `limit_ns` of host time has passed with the same progress count while a thread held the token and
    // was not pacing. Any change (or no holder, or pacing) restarts the count from `now_ns`.
    bool stuck(const xkrnl::LockstepProgress& p, uint64_t now_ns);

private:
    uint64_t limit_ns_;
    bool seen_ = false;
    uint64_t last_progress_ = 0;
    uint64_t since_ns_ = 0;
};

// "lockstep: token held by thread <id> for 10 s at EIP 0x<eip> [<symbol>]" (spec M4b-D10).
std::string format_stuck_line(uint32_t thread_id, uint32_t eip, const std::string& symbol);

// Ends the process with `code` after logging `line`; it must not return. Each host passes its own (jsrf.exe:
// runtime::end_process), which also writes the host's own summary lines first.
using EndProcess = void (*)(unsigned code, const char* line);

// Starts the watchdog's host thread (deterministic mode). It runs until the process ends; a stuck token ends the
// process through `end_process` with exit code 4.
void start_watchdog(xkrnl::Kernel& kernel, const symbols::SymbolDb& symbols, EndProcess end_process);

}  // namespace host::lockstep
