#pragma once
// Which decompiled functions replace their originals in a run (spec M7-D6): the --replacements rules, over any table
// of rows with a name, an address and a planted flag. The hybrid host's game::replacements()
// (host/patch/game_replacements.h) and the native host's game overrides (host_native/runtime/game_overrides.h) are
// both chosen by them, so one --replacements file means the same functions on both hosts (spec M14-D10, D11).
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace host::patch {

struct RowRef {
    std::string name;
    uint32_t address = 0;
    bool planted = false;   // a deliberately wrong row for the harness's own test (spec M7 §1): on only by name
};

// Every row that is not planted, by index in table order: what a run without --replacements uses.
std::vector<size_t> default_rows(const std::vector<RowRef>& rows);

// The rows a --replacements file turns on, by index in table order. It starts from default_rows and applies its lines
// in order: `name` turns a row on (a planted one too), `-name` turns it off, `-*` turns every row off, and blank lines
// and lines starting with '#' are skipped. Fails, with `err` naming the line, on an unknown name, and when two rows
// that are on replace the same address.
std::optional<std::vector<size_t>> choose_rows(const std::string& text, const std::vector<RowRef>& rows,
                                               std::string& err);

// A row's original first bytes, which the host checks before it overrides the function: "558BEC..." for `n` bytes,
// upper case; and the bytes a row's hex text names, empty when the text is not an even number of hex digits.
std::string hex_bytes(const uint8_t* p, size_t n);
std::vector<uint8_t> parse_hex(const char* text);

}  // namespace host::patch
