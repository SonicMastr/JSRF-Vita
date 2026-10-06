#pragma once
// The host side of A/B mode (spec M7 §1 criterion 3, M7-D4, D5, M9-D7): game::AbServices for the replacements listed
// with --ab. On the first call of one of them and every nth after it, it snapshots the compared memory (the game
// globals and the row's footprint for this call), puts the original's first bytes back, runs the original through
// xkrnl::call_guest_regs, writes the JMP again, keeps what the original left and restores the snapshot; after the
// replacement has run, it compares the replacement's registers and memory with the original's and calls `stop` with
// a line naming the first difference.
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "game/hybrid/replacements.h"
#include "loader/va_span.h"

namespace host::patch {

// Host memory compared after each A/B call: the game's globals in jsrf.exe (spec M4b-D8's game_globals,
// 0x001EB760-0x0027E074), a buffer in tests.
struct AbRegion {
    uint32_t va = 0;        // the guest address, for the report
    uint8_t* host = nullptr;
    uint32_t size = 0;
};

struct AbConfig {
    std::vector<const game::Replacement*> rows;   // the replacements to compare, already patched with their ab_entry
    uint32_t every = 64;                         // compare the first call of each, then every nth
    loader::VaSpan code;                         // where the rows' originals are
    std::vector<AbRegion> regions;
    std::function<void(const std::string&)> stop;   // ends the run (exit code 5 in jsrf.exe); tests record the line
    // A count that changes whenever another guest thread or a DPC may have run: in jsrf.exe the run token's hand-offs
    // plus the virtual clock (spec M7-D4). A comparison whose original changed it stops the run. Empty: not checked.
    std::function<uint64_t()> kernel_activity;
    // The stack scrub (spec M11-D8), on when scrub_bytes > 0: every row in `scrubbed`, already patched with its
    // ab_entry, zeroes up to scrub_bytes of guest stack below its call after each call; those in `originals` (rows not
    // replaced) run their original there. The compared rows may be among `scrubbed`.
    std::vector<const game::Replacement*> scrubbed;
    std::vector<const game::Replacement*> originals;
    uint32_t scrub_bytes = 0;
};

// The guest stack the stack scrub zeroes: one page below each call (spec M11-D8).
constexpr uint32_t kStackScrubBytes = 0x1000;

// Starts A/B for config.rows, and the stack scrub for config.scrubbed: reads each row's JMP from `code` (so call it
// after the rows are patched) and installs the game library's services. False with `err` when a row's site is outside `code`, when two rows share a function,
// or when a row takes a pointer or reference parameter or is a method and declares no footprint: writes through those
// would be neither compared nor undone, so they would happen twice (spec M7-D5, M9-D7).
bool start_ab(AbConfig config, std::string& err);
// Stops A/B (tests).
void stop_ab();
// How many comparisons have been made so far.
uint64_t ab_comparisons();
// The line jsrf.exe logs as it ends, with the count per row ("A/B: 1234 comparisons (rng_seed 2, rng_next_unit
// 1232)"), or "" when A/B is off.
std::string ab_summary();

// The default region list for jsrf.exe: game_globals at their own addresses.
std::vector<AbRegion> game_global_regions();

}  // namespace host::patch
