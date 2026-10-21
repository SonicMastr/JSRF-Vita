#pragma once
// The decompiled game functions that override their translations on the native host (spec M14-D11): the override
// lists game/overrides/<area>.inc, which the hybrid host's replacement table expands too (game/hybrid/src/rows/), here
// as adapters. A function's original is checked by its first bytes in the mapped XBE before its override goes in.
#include <game/recomp/runtime.h>
#include <xkrnl/adapter.h>

#include <cstdint>
#include <vector>

#include "typed_game_row.h"

namespace native {

struct GameOverride {
    uint32_t address = 0;       // the original's entry
    const char* name = "";      // as the hybrid host's row names it: what --replacements files and logs use
    const char* bytes = "";     // the original's first bytes in hex
    xkrnl::NativeEntry entry = nullptr;   // the function's adapter for the original's convention
    xkrnl::CallShape shape{};   // what the hybrid host's entry for it copies and keeps (run_game_row)
    // Its compile-time bridge (run_typed_game_row, typed_game_row.h), which its slot runs: what run_game_row with
    // `entry` and `shape` does, with the shape a constant and the function called directly (spec M18-D7 T5.1).
    game::recomp::Function bridge = nullptr;
    // Spec M20-D2: the function called from dwords, with no guest stack (decompiled code calling it through the
    // guest-call registry, guest_service.h), and the convention its row stands in for.
    xkrnl::WordInvoker direct = nullptr;
    xkrnl::CallConv convention = xkrnl::CallConv::None;
};

// The row of portable function F standing in for an original of convention C: its adapter, call shape and
// compile-time bridge all from the one F and C, so the bridge its slot runs is always the one for the adapter and
// shape game_row_matches knows it by. game_overrides.cpp's JSRF_ROW builds every row through it.
template <auto F, xkrnl::CallConv C>
GameOverride make_game_override(uint32_t address, const char* name, const char* bytes) {
    GameOverride row;
    row.address = address;
    row.name = name;
    row.bytes = bytes;
    row.entry = xkrnl::portable_adapter<F, C>();
    row.shape = xkrnl::portable_call_shape<F, C>();
    row.bridge = &run_typed_game_row<F, C>;
    row.direct = xkrnl::portable_word_invoker<F, C>();
    row.convention = C;
    return row;
}

// Every row of every area's list, in the hybrid host's table order (game/hybrid/src/replacements.cpp).
const std::vector<GameOverride>& game_overrides();

}  // namespace native
