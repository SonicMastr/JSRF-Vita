// Input scripts (spec M4a §4.2, plan ruling R3): the parser with its line-numbered errors, the writer, and the
// comparison of two scripts' effects (ruling R4).
#include <doctest/doctest.h>

#include <string>
#include <vector>

#include "input/script.h"

using host::input::parse_script;
using host::input::Script;
using host::input::ScriptLine;

namespace {

Script parse_ok(const std::string& text) {
    std::string err;
    std::optional<Script> script = parse_script(text, err);
    REQUIRE_MESSAGE(script, err);
    return *script;
}

std::string join_changes(const std::vector<ScriptLine>& lines) {
    std::string text;
    for (const ScriptLine& line : lines) text += (text.empty() ? "" : "|") + host::input::format_line(line);
    return text;
}

}  // namespace

TEST_CASE("parse_script reads the example of spec M4a §4.2") {
    const Script s = parse_ok(
        "# poll port buttons [lt rt lx ly rx ry]\n"
        "1500 0 START\n"
        "1510 0 -\n"
        "2900 0 A\n"
        "2910 0 -\n"
        "3000 0 - 0 0 0 32767 0 0\n");
    REQUIRE(s.lines.size() == 5);
    CHECK(s.lines[0].poll == 1500);
    CHECK(s.lines[0].port == 0);
    CHECK(s.lines[0].state.buttons == xapi::kButtonStart);
    CHECK(s.lines[0].line_number == 2);
    CHECK(s.lines[1].state == xapi::GamepadState{});
    CHECK(s.lines[2].state.analog[xapi::kAnalogA] == 255);
    CHECK(s.lines[4].state.thumb_ly == 32767);
    CHECK(s.lines[4].state.thumb_lx == 0);
    CHECK(s.lines[4].line_number == 6);
}

TEST_CASE("every button name sets its wButtons bit or its analog byte to 255") {
    struct Case {
        const char* name;
        uint16_t bit;
        int analog;   // -1: digital
    };
    const Case cases[] = {
        {"UP", xapi::kButtonDpadUp, -1},       {"DOWN", xapi::kButtonDpadDown, -1},
        {"LEFT", xapi::kButtonDpadLeft, -1},   {"RIGHT", xapi::kButtonDpadRight, -1},
        {"START", xapi::kButtonStart, -1},     {"BACK", xapi::kButtonBack, -1},
        {"LTHUMB", xapi::kButtonLeftThumb, -1}, {"RTHUMB", xapi::kButtonRightThumb, -1},
        {"A", 0, xapi::kAnalogA},              {"B", 0, xapi::kAnalogB},
        {"X", 0, xapi::kAnalogX},              {"Y", 0, xapi::kAnalogY},
        {"BLACK", 0, xapi::kAnalogBlack},      {"WHITE", 0, xapi::kAnalogWhite},
        {"LT", 0, xapi::kAnalogLeftTrigger},   {"RT", 0, xapi::kAnalogRightTrigger},
    };
    for (const Case& c : cases) {
        CAPTURE(c.name);
        const Script s = parse_ok(std::string("0 0 ") + c.name + "\n");
        xapi::GamepadState expected;
        if (c.analog < 0)
            expected.buttons = c.bit;
        else
            expected.analog[c.analog] = 255;
        CHECK(s.lines.at(0).state == expected);
    }
    const Script combined = parse_ok("0 0 UP+START+A\n");
    CHECK(combined.lines[0].state.buttons == (xapi::kButtonDpadUp | xapi::kButtonStart));
    CHECK(combined.lines[0].state.analog[xapi::kAnalogA] == 255);
}

TEST_CASE("explicit trigger fields override LT and RT, and thumb fields come after them") {
    const Script s = parse_ok("7 2 LT+RT+A 10 0\n8 3 - 0 255 -32768 32767 1 -1\n");
    CHECK(s.lines[0].port == 2);
    CHECK(s.lines[0].state.analog[xapi::kAnalogLeftTrigger] == 10);
    CHECK(s.lines[0].state.analog[xapi::kAnalogRightTrigger] == 0);
    CHECK(s.lines[0].state.analog[xapi::kAnalogA] == 255);
    CHECK(s.lines[1].state.analog[xapi::kAnalogRightTrigger] == 255);
    CHECK(s.lines[1].state.thumb_lx == -32768);
    CHECK(s.lines[1].state.thumb_ly == 32767);
    CHECK(s.lines[1].state.thumb_rx == 1);
    CHECK(s.lines[1].state.thumb_ry == -1);
}

TEST_CASE("parse_script skips blank lines and comments and accepts tabs and CRLF") {
    const Script s = parse_ok("\n   \n# a comment\n5\t1\tB # trailing comment\r\n");
    REQUIRE(s.lines.size() == 1);
    CHECK(s.lines[0].poll == 5);
    CHECK(s.lines[0].port == 1);
    CHECK(s.lines[0].state.analog[xapi::kAnalogB] == 255);
    CHECK(s.lines[0].line_number == 4);
    CHECK(parse_ok("").lines.empty());
    CHECK(parse_ok("20 1 disconnect\n").lines[0].disconnect);
}

TEST_CASE("parse_script names the line and the reason of every error") {
    const std::string format =
        "expected <poll> <port> <buttons> [<lt> <rt> [<lx> <ly> <rx> <ry>]] or <poll> <port> disconnect";
    struct Case {
        const char* text;
        std::string err;
    };
    const Case cases[] = {
        {"1500 0", "line 1: " + format},
        {"1500 0 A 1", "line 1: " + format},
        {"1500 0 A 1 2 3 4 5 6 7", "line 1: " + format},
        {"1 0 disconnect 5", "line 1: " + format},
        {"x 0 A", "line 1: poll 'x' is not a whole number from 0 to 4294967295"},
        {"-1 0 A", "line 1: poll '-1' is not a whole number from 0 to 4294967295"},
        {"4294967296 0 A", "line 1: poll '4294967296' is not a whole number from 0 to 4294967295"},
        {"1 4 A", "line 1: port '4' is not 0, 1, 2 or 3"},
        {"1 0 FOO", "line 1: unknown button 'FOO'"},
        {"1 0 A+a", "line 1: unknown button 'a'"},
        {"1 0 A++B", "line 1: unknown button ''"},
        {"1 0 A+A", "line 1: button A appears twice"},
        {"1 0 A 256 0", "line 1: trigger '256' is not a whole number from 0 to 255"},
        {"1 0 A 0 0 0 32768 0 0", "line 1: thumb '32768' is not a whole number from -32768 to 32767"},
        {"0 1 disconnect", "line 1: a port cannot be disconnected at poll 0; leave it out of the script instead"},
        {"10 0 A\n# c\n10 0 B", "line 3: poll 10 for port 0 is not after poll 10 on line 1"},
        {"10 0 A\n5 1 B\n9 0 -", "line 3: poll 9 for port 0 is not after poll 10 on line 1"},
        {"10 0 A\n20 0 disconnect\n30 0 B", "line 3: port 0 was disconnected on line 2; a port cannot be reconnected"},
    };
    for (const Case& c : cases) {
        CAPTURE(c.text);
        std::string err;
        CHECK_FALSE(parse_script(c.text, err).has_value());
        CHECK(err == c.err);
    }
}

TEST_CASE("format_line writes the canonical form") {
    ScriptLine line;
    line.poll = 1500;
    line.state.buttons = xapi::kButtonStart;
    CHECK(host::input::format_line(line) == "1500 0 START");

    line = ScriptLine{};
    line.poll = 1510;
    CHECK(host::input::format_line(line) == "1510 0 -");

    line = ScriptLine{};
    line.poll = 7;
    line.port = 1;
    line.state.buttons = xapi::kButtonDpadUp | xapi::kButtonStart;
    line.state.analog[xapi::kAnalogA] = 255;
    line.state.analog[xapi::kAnalogWhite] = 255;
    line.state.analog[xapi::kAnalogLeftTrigger] = 255;
    CHECK(host::input::format_line(line) == "7 1 UP+START+A+WHITE+LT");

    line = ScriptLine{};
    line.poll = 7;
    line.port = 1;
    line.state.analog[xapi::kAnalogLeftTrigger] = 128;   // not off or full: written as a field
    CHECK(host::input::format_line(line) == "7 1 - 128 0");

    line = ScriptLine{};
    line.poll = 3000;
    line.state.thumb_ly = 32767;
    CHECK(host::input::format_line(line) == "3000 0 - 0 0 0 32767 0 0");

    line = ScriptLine{};
    line.poll = 8;
    line.port = 3;
    line.state.analog[xapi::kAnalogLeftTrigger] = 255;
    line.state.thumb_lx = -1;   // thumb fields follow trigger fields, so LT becomes the field 255, not the name
    CHECK(host::input::format_line(line) == "8 3 - 255 0 -1 0 0 0");

    line = ScriptLine{};
    line.poll = 40;
    line.port = 2;
    line.disconnect = true;
    CHECK(host::input::format_line(line) == "40 2 disconnect");
}

TEST_CASE("write_script starts with the header and parses back to the same lines") {
    const Script original = parse_ok(
        "1 0 START+A\n2 0 -\n3 0 LT+RT\n4 0 - 128 3\n5 0 B 0 0 -5 6 -7 8\n6 1 WHITE+BLACK+X+Y\n7 1 disconnect\n");
    const std::string text = host::input::write_script(original);
    CHECK(text.rfind(std::string(host::input::kScriptHeader) + "\n", 0) == 0);
    const Script again = parse_ok(text);
    CHECK(again.lines == original.lines);   // operator== ignores line numbers
}

TEST_CASE("normalized_changes adds the neutral start, drops repeats and sorts by poll and port (ruling R4)") {
    const Script script = parse_ok("10 0 START\n20 0 START\n30 0 -\n0 1 A\n5 1 A\n9 1 disconnect\n");
    CHECK(join_changes(host::input::normalized_changes(script)) ==
          "0 0 -|0 1 A|9 1 disconnect|10 0 START|30 0 -");
    // The same effect written as a recording writes it: the first poll of each port, then each change.
    const Script recording = parse_ok("0 0 -\n0 1 A\n9 1 disconnect\n10 0 START\n30 0 -\n");
    CHECK(host::input::normalized_changes(recording) == host::input::normalized_changes(script));
}
