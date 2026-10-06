#pragma once
// The host side of A/B mode (spec M7 §1 criterion 3, M7-D4, D5): game::AbServices for the replacements listed with
// --ab. On every nth call of one of them it snapshots the compared memory, puts the original's first bytes back,
// runs the original through xkrnl::call_guest_regs, writes the JMP again, keeps what the original left and restores
// the snapshot; after the replacement has run, it compares the replacement's registers and memory with the
// original's and calls `stop` with a line naming the first difference.
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "game/replacements.h"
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
    uint32_t every = 64;                         // compare every nth call of each
    loader::VaSpan code;                         // where the rows' originals are
    std::vector<AbRegion> regions;
    std::function<void(const std::string&)> stop;   // ends the run (exit code 5 in jsrf.exe); tests record the line
};

// Starts A/B for config.rows: reads each row's JMP from `code` (so call it after the rows are patched) and installs
// the game library's services. False with `err` when a row's site is outside `code`.
bool start_ab(AbConfig config, std::string& err);
// Stops A/B (tests).
void stop_ab();
// How many comparisons have been made so far.
uint64_t ab_comparisons();
// The line jsrf.exe logs as it ends ("A/B: 1234 comparisons"), or "" when A/B is off.
std::string ab_summary();

// The default region list for jsrf.exe: game_globals at their own addresses.
std::vector<AbRegion> game_global_regions();

}  // namespace host::patch
