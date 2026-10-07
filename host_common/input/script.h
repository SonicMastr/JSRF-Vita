#pragma once
// Input scripts (spec M4a §4.2): plain text, one state change per line, keyed by the per-port XInputGetState poll
// index (M4a-D4). This file holds the model, the parser, the writer and the comparison of two scripts' effects;
// ScriptInput plays a script and RecordingInput writes one. The rules the plan fixed are ruling R3 (parsing) and
// ruling R4 (recordings, comparison).
#include <xapi/input.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace host::input {

constexpr int kPorts = 4;   // Xbox controller ports 0-3

// One line of a script.
struct ScriptLine {
    uint32_t poll = 0;           // the port's XInputGetState index from which this line applies
    int port = 0;                // 0-3
    bool disconnect = false;     // `<poll> <port> disconnect`: the port is unplugged before poll `poll`
    xapi::GamepadState state;    // the pad's state from `poll` on (unused for a disconnect)
    int line_number = 0;         // the 1-based line it was parsed from; 0 for lines made in code

    // Two lines describe the same change when poll, port, disconnect and state match. line_number is only for
    // messages and is not compared.
    bool operator==(const ScriptLine& other) const;
};

struct Script {
    std::vector<ScriptLine> lines;   // in file order
};

// The comment the writer puts on the first line (RecordingInput writes it at the top of a recording).
extern const char* const kScriptHeader;

// Parses a script. On error returns nullopt and sets err to "line <n>: <reason>".
std::optional<Script> parse_script(std::string_view text, std::string& err);

// One line in the canonical form: `<poll> <port> <buttons>[ <lt> <rt>[ <lx> <ly> <rx> <ry>]]` or
// `<poll> <port> disconnect`. Buttons are written in the spec's order, `-` for none. Trigger fields are written when a
// trigger is neither 0 nor 255 or when thumb fields follow; thumb fields when a thumb is not 0. A, B, X, Y, Black and
// White are written as names when their byte is not 0 (every source makes them 0 or 255, M4a-D5).
std::string format_line(const ScriptLine& line);

// kScriptHeader, then format_line of every line, each ending in "\n".
std::string write_script(const Script& script);

// What a script does, in a form two scripts can be compared by (ruling R4): for each port it names, a neutral line at
// poll 0 unless its first line is at poll 0, then each line that changes the port's state (repeats dropped) and its
// disconnect; all sorted by poll, then port. line_number is 0.
std::vector<ScriptLine> normalized_changes(const Script& script);

}  // namespace host::input
