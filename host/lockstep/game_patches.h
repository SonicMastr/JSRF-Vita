#pragma once
// Game-code patches (spec M4b-D6): for each replacement, the symbols/game_patches.csv row of the same name gives the
// address and the original leading bytes; the bytes are checked, then a JMP rel32 to the replacement overwrites the
// first 5. A minimal table that the M7 game-code replacement mechanism (umbrella spec §6.4) absorbs later.
#include <string>
#include <vector>

#include "loader/va_span.h"
#include "lockstep/cri_glue.h"
#include "patch/redirect.h"
#include "symbols/symbol_db.h"

namespace host::lockstep {

// False with err set when a replacement has no row, a row has no replacement, a row has fewer than 5 bytes or lies
// outside `mem`, or the bytes in memory differ (which also rejects a second application). `log` receives the 5
// original bytes of each JMP.
bool apply_game_patches(const std::vector<symbols::GamePatchSym>& rows, const std::vector<GameReplacement>& replacements,
                        loader::VaSpan mem, std::string& err, std::vector<patch::PatchRecord>* log = nullptr);

}  // namespace host::lockstep
