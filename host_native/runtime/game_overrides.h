#pragma once
// The decompiled game functions that override their translations on the native host (spec M14-D11): the override
// lists game/overrides/<area>.inc, which the hybrid host's replacement table expands too (game/hybrid/src/rows/), here
// as adapters. A function's original is checked by its first bytes in the mapped XBE before its override goes in.
#include <xkrnl/adapter.h>

#include <cstdint>
#include <vector>

namespace native {

struct GameOverride {
    uint32_t address = 0;       // the original's entry
    const char* name = "";      // as the hybrid host's row names it: what --replacements files and logs use
    const char* bytes = "";     // the original's first bytes in hex
    xkrnl::NativeEntry entry = nullptr;   // the function's adapter for the original's convention
    xkrnl::CallShape shape{};   // what the hybrid host's entry for it copies and keeps (run_game_row)
};

// Every row of every area's list, in the hybrid host's table order (game/hybrid/src/replacements.cpp).
const std::vector<GameOverride>& game_overrides();

}  // namespace native
