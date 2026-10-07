#include "input/script.h"

#include <algorithm>
#include <charconv>
#include <iterator>

namespace host::input {

const char* const kScriptHeader =
    "# jsrf input script (spec M4a 4.2): <poll> <port> <buttons> [<lt> <rt> [<lx> <ly> <rx> <ry>]] | <poll> <port> disconnect";

namespace {

// A button name of spec M4a §4.2 and what it sets: a wButtons bit, or an analog byte set to 255.
struct ButtonName {
    const char* name;
    uint16_t digital_bit;   // 0 for an analog button
    int analog_index;       // -1 for a digital button
};
// In the spec's order, which is also the order the writer uses.
constexpr ButtonName kButtonNames[] = {
    {"UP", xapi::kButtonDpadUp, -1},          {"DOWN", xapi::kButtonDpadDown, -1},
    {"LEFT", xapi::kButtonDpadLeft, -1},      {"RIGHT", xapi::kButtonDpadRight, -1},
    {"START", xapi::kButtonStart, -1},        {"BACK", xapi::kButtonBack, -1},
    {"LTHUMB", xapi::kButtonLeftThumb, -1},   {"RTHUMB", xapi::kButtonRightThumb, -1},
    {"A", 0, xapi::kAnalogA},                 {"B", 0, xapi::kAnalogB},
    {"X", 0, xapi::kAnalogX},                 {"Y", 0, xapi::kAnalogY},
    {"BLACK", 0, xapi::kAnalogBlack},         {"WHITE", 0, xapi::kAnalogWhite},
    {"LT", 0, xapi::kAnalogLeftTrigger},      {"RT", 0, xapi::kAnalogRightTrigger},
};

constexpr uint8_t kPressed = 255;   // a named analog button (spec M4a §4.2)

constexpr const char* kLineFormat =
    "expected <poll> <port> <buttons> [<lt> <rt> [<lx> <ly> <rx> <ry>]] or <poll> <port> disconnect";

// A space or tab separates fields; '\r' is there when a script was saved with CRLF line endings.
bool is_separator(char c) {
    return c == ' ' || c == '\t' || c == '\r';
}

// The fields of one line: the text before any '#', split at separators.
std::vector<std::string_view> split_fields(std::string_view line) {
    const size_t hash = line.find('#');
    if (hash != std::string_view::npos) line = line.substr(0, hash);
    std::vector<std::string_view> fields;
    size_t i = 0;
    while (i < line.size()) {
        while (i < line.size() && is_separator(line[i])) ++i;
        const size_t start = i;
        while (i < line.size() && !is_separator(line[i])) ++i;
        if (i > start) fields.push_back(line.substr(start, i - start));
    }
    return fields;
}

// A whole decimal number from low to high and nothing else: no '+', no spaces, no hex.
template <typename Int>
bool parse_number(std::string_view text, long long low, long long high, Int& out) {
    long long value = 0;
    const char* end = text.data() + text.size();
    const auto [stop, error] = std::from_chars(text.data(), end, value);
    if (error != std::errc() || stop != end || value < low || value > high) return false;
    out = Int(value);
    return true;
}

// "-", or names joined by '+'. Sets the named bits and analog bytes in `state`; on error sets `reason`.
bool parse_buttons(std::string_view field, xapi::GamepadState& state, std::string& reason) {
    if (field == "-") return true;
    uint32_t named = 0;   // bit i: kButtonNames[i] already appeared on this line
    size_t start = 0;
    for (;;) {
        const size_t plus = field.find('+', start);
        const std::string_view name = field.substr(start, plus == std::string_view::npos ? plus : plus - start);
        int index = -1;
        for (size_t i = 0; i < std::size(kButtonNames); ++i)
            if (name == kButtonNames[i].name) index = int(i);
        if (index < 0) {
            reason = "unknown button '" + std::string(name) + "'";
            return false;
        }
        if (named & (1u << index)) {
            reason = "button " + std::string(name) + " appears twice";
            return false;
        }
        named |= 1u << index;
        const ButtonName& button = kButtonNames[size_t(index)];
        if (button.analog_index < 0)
            state.buttons = uint16_t(state.buttons | button.digital_bit);
        else
            state.analog[button.analog_index] = kPressed;
        if (plus == std::string_view::npos) return true;
        start = plus + 1;
    }
}

// One non-empty line's fields into `line` (everything but the per-port order checks).
bool parse_fields(const std::vector<std::string_view>& fields, ScriptLine& line, std::string& reason) {
    const bool disconnect = fields.size() == 3 && fields[2] == "disconnect";
    if (!disconnect && fields.size() != 3 && fields.size() != 5 && fields.size() != 9) {
        reason = kLineFormat;
        return false;
    }
    if (!parse_number(fields[0], 0, 4294967295LL, line.poll)) {
        reason = "poll '" + std::string(fields[0]) + "' is not a whole number from 0 to 4294967295";
        return false;
    }
    if (!parse_number(fields[1], 0, kPorts - 1, line.port)) {
        reason = "port '" + std::string(fields[1]) + "' is not 0, 1, 2 or 3";
        return false;
    }
    if (disconnect) {
        if (line.poll == 0) {
            reason = "a port cannot be disconnected at poll 0; leave it out of the script instead";
            return false;
        }
        line.disconnect = true;
        return true;
    }
    if (!parse_buttons(fields[2], line.state, reason)) return false;
    if (fields.size() >= 5) {
        uint8_t* triggers[2] = {&line.state.analog[xapi::kAnalogLeftTrigger],
                                &line.state.analog[xapi::kAnalogRightTrigger]};
        for (size_t i = 0; i < 2; ++i) {
            if (!parse_number(fields[3 + i], 0, 255, *triggers[i])) {
                reason = "trigger '" + std::string(fields[3 + i]) + "' is not a whole number from 0 to 255";
                return false;
            }
        }
    }
    if (fields.size() == 9) {
        int16_t* thumbs[4] = {&line.state.thumb_lx, &line.state.thumb_ly, &line.state.thumb_rx, &line.state.thumb_ry};
        for (size_t i = 0; i < 4; ++i) {
            if (!parse_number(fields[5 + i], -32768, 32767, *thumbs[i])) {
                reason = "thumb '" + std::string(fields[5 + i]) + "' is not a whole number from -32768 to 32767";
                return false;
            }
        }
    }
    return true;
}

std::string at_line(int line_number, const std::string& reason) {
    return "line " + std::to_string(line_number) + ": " + reason;
}

}  // namespace

bool ScriptLine::operator==(const ScriptLine& other) const {
    return poll == other.poll && port == other.port && disconnect == other.disconnect && state == other.state;
}

std::optional<Script> parse_script(std::string_view text, std::string& err) {
    Script script;
    int last_of_port[kPorts] = {-1, -1, -1, -1};   // index in script.lines of each port's latest line
    int line_number = 0;
    size_t position = 0;
    while (position < text.size()) {
        const size_t newline = text.find('\n', position);
        const std::string_view raw =
            text.substr(position, newline == std::string_view::npos ? std::string_view::npos : newline - position);
        position = newline == std::string_view::npos ? text.size() : newline + 1;
        ++line_number;
        const std::vector<std::string_view> fields = split_fields(raw);
        if (fields.empty()) continue;
        ScriptLine line;
        line.line_number = line_number;
        std::string reason;
        if (!parse_fields(fields, line, reason)) {
            err = at_line(line_number, reason);
            return std::nullopt;
        }
        const int previous_index = last_of_port[line.port];
        if (previous_index >= 0) {
            const ScriptLine& previous = script.lines[size_t(previous_index)];
            if (previous.disconnect) {
                err = at_line(line_number, "port " + std::to_string(line.port) + " was disconnected on line " +
                                               std::to_string(previous.line_number) + "; a port cannot be reconnected");
                return std::nullopt;
            }
            if (line.poll <= previous.poll) {
                err = at_line(line_number, "poll " + std::to_string(line.poll) + " for port " +
                                               std::to_string(line.port) + " is not after poll " +
                                               std::to_string(previous.poll) + " on line " +
                                               std::to_string(previous.line_number));
                return std::nullopt;
            }
        }
        last_of_port[line.port] = int(script.lines.size());
        script.lines.push_back(line);
    }
    return script;
}

std::string format_line(const ScriptLine& line) {
    std::string text = std::to_string(line.poll) + " " + std::to_string(line.port) + " ";
    if (line.disconnect) return text + "disconnect";
    const xapi::GamepadState& s = line.state;
    const uint8_t lt = s.analog[xapi::kAnalogLeftTrigger];
    const uint8_t rt = s.analog[xapi::kAnalogRightTrigger];
    const bool thumb_fields = s.thumb_lx != 0 || s.thumb_ly != 0 || s.thumb_rx != 0 || s.thumb_ry != 0;
    const bool triggers_off_or_full = (lt == 0 || lt == kPressed) && (rt == 0 || rt == kPressed);
    // The format has no thumb fields without trigger fields before them.
    const bool trigger_fields = thumb_fields || !triggers_off_or_full;
    std::string buttons;
    for (const ButtonName& b : kButtonNames) {
        bool pressed = false;
        if (b.analog_index < 0)
            pressed = (s.buttons & b.digital_bit) != 0;
        else if (b.analog_index == xapi::kAnalogLeftTrigger || b.analog_index == xapi::kAnalogRightTrigger)
            pressed = !trigger_fields && s.analog[b.analog_index] == kPressed;
        else
            pressed = s.analog[b.analog_index] != 0;
        if (!pressed) continue;
        if (!buttons.empty()) buttons += "+";
        buttons += b.name;
    }
    text += buttons.empty() ? "-" : buttons;
    if (trigger_fields) text += " " + std::to_string(lt) + " " + std::to_string(rt);
    if (thumb_fields)
        text += " " + std::to_string(s.thumb_lx) + " " + std::to_string(s.thumb_ly) + " " + std::to_string(s.thumb_rx) +
                " " + std::to_string(s.thumb_ry);
    return text;
}

std::string write_script(const Script& script) {
    std::string text = std::string(kScriptHeader) + "\n";
    for (const ScriptLine& line : script.lines) text += format_line(line) + "\n";
    return text;
}

std::vector<ScriptLine> normalized_changes(const Script& script) {
    std::vector<ScriptLine> changes;
    for (int port = 0; port < kPorts; ++port) {
        bool first = true;
        xapi::GamepadState previous;   // neutral: every named port starts connected and neutral (ruling R3)
        for (const ScriptLine& line : script.lines) {
            if (line.port != port) continue;
            ScriptLine change = line;
            change.line_number = 0;
            if (first && line.poll > 0) {
                ScriptLine neutral;
                neutral.port = port;
                changes.push_back(neutral);
            }
            if (line.disconnect) {
                changes.push_back(change);
                break;
            }
            if ((first && line.poll == 0) || line.state != previous) changes.push_back(change);
            previous = line.state;
            first = false;
        }
    }
    std::stable_sort(changes.begin(), changes.end(), [](const ScriptLine& a, const ScriptLine& b) {
        return a.poll != b.poll ? a.poll < b.poll : a.port < b.port;
    });
    return changes;
}

}  // namespace host::input
