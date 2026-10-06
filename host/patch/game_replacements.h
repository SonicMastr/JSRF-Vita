#pragma once
// Game-function replacements at boot (spec M7-D2, D6): which rows of game::replacements() are on, and the byte-checked
// JMP patch over each original.
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "game/hybrid/replacements.h"
#include "loader/va_span.h"
#include "patch/exec_arena.h"
#include "patch/redirect.h"

namespace host::patch {

// Every row that is not planted, in table order: what a run without --replacements uses.
std::vector<const game::Replacement*> default_replacements(const std::vector<game::Replacement>& table);

// The rows a --replacements file turns on (spec M7-D6). It starts from default_replacements and applies its lines in
// order: `name` turns a row on (a planted one too), `-name` turns it off, `-*` turns every row off, and blank lines
// and lines starting with '#' are skipped. The result is in table order. Fails, with `err` naming the line, on an
// unknown name, and when two rows that are on replace the same address.
std::optional<std::vector<const game::Replacement*>> choose_replacements(
    const std::string& text, const std::vector<game::Replacement>& table, std::string& err);

// For each chosen row: checks that the original's first bytes (the row's hex `bytes`, at least 5) are in `mem`, then
// writes a JMP rel32 over the first 5 to the row's register-keeping stub (spec M12-D13, patch/register_keeper.h),
// written in `stubs`, which calls route(the row's function), or route(its ab_entry) for a row in `ab` (spec M7 §1
// criterion 3), and gives the caller back its ECX and EDX. `route` is the identity in normal mode and the guest-entry
// stub of spec M4b-D13 in deterministic mode. `log` receives each JMP's 5 original bytes.
bool apply_game_replacements(const std::vector<const game::Replacement*>& chosen,
                             const std::vector<const game::Replacement*>& ab, loader::VaSpan mem,
                             const std::function<uint32_t(uint32_t)>& route, ExecArena& stubs, std::string& err,
                             std::vector<PatchRecord>* log = nullptr);

// "558BEC..." for `n` bytes, upper case.
std::string hex_bytes(const uint8_t* p, size_t n);
// The bytes a row's hex text names; empty when the text is not an even number of hex digits.
std::vector<uint8_t> parse_hex(const char* text);

}  // namespace host::patch
