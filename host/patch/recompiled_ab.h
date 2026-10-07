#pragma once
// A/B of recompiled rows (spec M13-D11): each compared call of a row runs its translation and its original on the same
// state and compares them, so a translation is checked on the game's own data.
//
// A compared call:
//   1. runs the translation with every guest write it makes logged (the old bytes, for undoing it);
//   2. if the translation called out to x86 code (a kernel or library function, an original) or other code may have
//      run, it is not compared: those effects cannot be undone, so the call keeps them and counts as skipped; nor is
//      a call that read the time stamp counter (the original reads the processor's, spec M13-D12), nor one whose write
//      log outgrew its cap or that holds an inner call which kept its effects (recompiled_ab_log.h);
//   3. otherwise it keeps the translation's registers and the bytes it wrote and a copy of the game globals, undoes
//      its writes, and runs the original (its first bytes put back) from the same registers;
//   4. compares the general registers, ESP, XMM0-7, the x87 control word and ST0 for a float result, and every byte
//      the translation wrote, and stops the run at the first difference. The game globals (which would show a write
//      of the original's that the translation misses) are compared on the first comparison of each function and
//      every `globals_every`th after it: copying and comparing their 600 KB on every call made every-call A/B too
//      slow for the run token's watchdog.
// The run continues with the original's results, which equal the translation's. Where the original holds a copy of the
// host return address its x86 call got (the CRT's __SEH_prolog copies its return address), the guest's goes back in,
// as a run without A/B leaves it: the game reads stack it never wrote.
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "loader/va_span.h"
#include "patch/ab_harness.h"

namespace host::patch {

struct RecompiledAbConfig {
    std::vector<uint32_t> rows;                  // the rows to compare (all of them on), any order
    uint32_t every = 64;                         // compare the first call of each, then every nth
    loader::VaSpan code;                         // where the originals are
    // The first 5 bytes of each patched row's original, to put back for its run (a row with no entry has no JMP).
    std::map<uint32_t, std::vector<uint8_t>> originals;
    std::vector<AbRegion> regions;               // the game globals
    uint32_t globals_every = 64;                 // compare them on a function's first comparison and every nth
    std::function<void(const std::string&)> stop;   // ends the run (exit code 5 in jsrf.exe)
    std::function<uint64_t()> kernel_activity;   // as AbConfig::kernel_activity (spec M7-D4)
};

// Installs the A/B runner for config.rows (game::hybrid::set_row_runner). Call it after the rows are patched.
void start_recompiled_ab(RecompiledAbConfig config);
// Removes it (tests).
void stop_recompiled_ab();
// "A/B recompiled: <n> comparisons of <m> functions, <k> calls not compared (they called out)", or "" when off.
std::string recompiled_ab_summary();

}  // namespace host::patch
