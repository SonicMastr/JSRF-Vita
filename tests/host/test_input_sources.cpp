// The host's input sources (spec M4a §4.1, M4a-D3): a script played by poll index, a recorder that writes what it
// passes through in the script format, and live input from xplat.
#include <SDL3/SDL.h>
#include <doctest/doctest.h>
#include <xplat/xplat.h>

#include <array>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "input/live_input.h"
#include "input/recording_input.h"
#include "input/script.h"
#include "input/script_input.h"

using host::input::Script;

namespace {

Script parse_ok(const std::string& text) {
    std::string err;
    std::optional<Script> script = host::input::parse_script(text, err);
    REQUIRE_MESSAGE(script, err);
    return *script;
}

std::string read_file_text(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

// An inner source for the recorder's pass-through checks.
struct FakeInner : xapi::InputSource {
    std::vector<std::array<int, 3>> rumbles;
    uint32_t connected_mask() override { return 1; }
    uint32_t port_generation(int port) override { return uint32_t(port) + 40; }
    xapi::GamepadState state(int, uint32_t) override { return {}; }
    void rumble(int port, uint16_t left, uint16_t right) override { rumbles.push_back({port, left, right}); }
};

}  // namespace

TEST_CASE("ScriptInput connects the named ports and plays each line from its poll on") {
    host::input::ScriptInput input(parse_ok("10 0 START\n20 0 -\n5 1 A 0 128\n30 1 disconnect\n"));
    CHECK(input.connected_mask() == 0b11);   // both named ports, from the start (ruling R3)
    for (uint32_t poll = 0; poll < 26; ++poll) {
        CAPTURE(poll);
        const xapi::GamepadState s = input.state(0, poll);
        CHECK(s.buttons == ((poll >= 10 && poll < 20) ? xapi::kButtonStart : 0));
    }
    for (uint32_t poll = 0; poll < 29; ++poll) {
        CAPTURE(poll);
        const xapi::GamepadState s = input.state(1, poll);
        CHECK(s.analog[xapi::kAnalogA] == (poll >= 5 ? 255 : 0));
        CHECK(s.analog[xapi::kAnalogRightTrigger] == (poll >= 5 ? 128 : 0));
        CHECK(s.analog[xapi::kAnalogLeftTrigger] == 0);
    }
    CHECK(input.connected_mask() == 0b11);   // polls 0-28 served; the disconnect is before poll 30
    input.state(1, 29);
    CHECK(input.connected_mask() == 0b01);   // poll 29 served: port 1 is gone before poll 30
    input.rumble(0, 1, 2);                   // a script has no motors: ignored
}

TEST_CASE("ScriptInput leaves the ports a script does not name unplugged") {
    host::input::ScriptInput input(parse_ok("1 2 B\n"));
    CHECK(input.connected_mask() == 0b100);
}

TEST_CASE("RecordingInput writes the first poll, every change and the disconnect, and replays to the same changes") {
    const Script script = parse_ok("3 0 START\n5 0 -\n8 0 disconnect\n");
    host::input::ScriptInput inner(script);
    const std::filesystem::path file = std::filesystem::temp_directory_path() / "jsrf_test_recording.txt";
    std::string err;
    std::unique_ptr<host::input::RecordingInput> recorder = host::input::RecordingInput::create(inner, file, err);
    REQUIRE_MESSAGE(recorder, err);
    for (uint32_t poll = 0; poll < 8; ++poll) {
        CHECK(recorder->connected_mask() == 1);
        CHECK(recorder->state(0, poll).buttons == ((poll >= 3 && poll < 5) ? xapi::kButtonStart : 0));
    }
    CHECK(recorder->connected_mask() == 0);   // after poll 7 the script unplugs port 0
    recorder.reset();                          // closes the file
    const std::string text = read_file_text(file);
    CHECK(text == std::string(host::input::kScriptHeader) + "\n0 0 -\n3 0 START\n5 0 -\n8 0 disconnect\n");
    const Script recorded = parse_ok(text);
    CHECK(host::input::normalized_changes(recorded) == host::input::normalized_changes(script));
    std::filesystem::remove(file);
}

TEST_CASE("RecordingInput passes rumble and port generations through to the source it wraps") {
    FakeInner inner;
    const std::filesystem::path file = std::filesystem::temp_directory_path() / "jsrf_test_recording_passthrough.txt";
    std::string err;
    std::unique_ptr<host::input::RecordingInput> recorder = host::input::RecordingInput::create(inner, file, err);
    REQUIRE_MESSAGE(recorder, err);
    recorder->rumble(1, 7, 9);
    const std::vector<std::array<int, 3>> rumbles = {{1, 7, 9}};
    CHECK(inner.rumbles == rumbles);
    CHECK(recorder->port_generation(2) == 42);
    recorder.reset();
    std::filesystem::remove(file);
}

TEST_CASE("RecordingInput::create says which file it cannot create") {
    FakeInner inner;
    std::string err;
    CHECK(host::input::RecordingInput::create(inner, "Z:/jsrf/no/such/folder/rec.txt", err) == nullptr);
    CHECK(err == "cannot create the recording Z:/jsrf/no/such/folder/rec.txt");
}

TEST_CASE("to_gamepad_state copies every field of an xplat pad") {
    xplat_pad_state pad{};
    pad.buttons = 0x0011;
    const uint8_t analog[8] = {255, 0, 0, 0, 0, 255, 10, 20};
    for (int i = 0; i < 8; ++i) pad.analog[i] = analog[i];
    pad.thumb_lx = 1;
    pad.thumb_ly = -2;
    pad.thumb_rx = 3;
    pad.thumb_ry = -4;
    const xapi::GamepadState s = host::input::to_gamepad_state(pad);
    CHECK(s.buttons == 0x0011);
    for (int i = 0; i < 8; ++i) CHECK(s.analog[i] == analog[i]);
    CHECK(s.thumb_lx == 1);
    CHECK(s.thumb_ly == -2);
    CHECK(s.thumb_rx == 3);
    CHECK(s.thumb_ry == -4);
}

TEST_CASE("LiveInput reads the keyboard through xplat") {
    xplat_window* window = xplat_window_create("jsrf live input test", 64, 48, 1);
    if (!window) {
        MESSAGE("no SDL video (", xplat_last_error(), "); skipping");
        return;
    }
    xplat_input_init();
    xplat_pump_events();
    int gamepads = 0;
    SDL_free(SDL_GetGamepads(&gamepads));
    if (gamepads == 0) {
        host::input::LiveInput live;
        CHECK((live.connected_mask() & 1u) != 0);
        SDL_Event e{};
        e.type = SDL_EVENT_KEY_DOWN;
        e.key.scancode = SDL_SCANCODE_RETURN;
        e.key.down = true;
        REQUIRE(SDL_PushEvent(&e));
        xplat_pump_events();
        CHECK(live.state(0, 0).buttons == xapi::kButtonStart);
        e.type = SDL_EVENT_KEY_UP;
        e.key.down = false;
        REQUIRE(SDL_PushEvent(&e));
        xplat_pump_events();
        CHECK(live.state(0, 1).buttons == 0);
    } else {
        MESSAGE("a gamepad is plugged in, so the keyboard has no port (M4a-D6); skipping");
    }
    xplat_input_shutdown();
    xplat_window_destroy(window);
}

TEST_CASE("a recording starts with the lockstep header when given one, and still parses as a script (amendment A9)") {
    FakeInner inner;
    const std::filesystem::path file = std::filesystem::temp_directory_path() / "jsrf_test_recording_preamble.txt";
    std::string err;
    std::unique_ptr<host::input::RecordingInput> recorder =
        host::input::RecordingInput::create(inner, file, err, "# jsrf-lockstep 1\n# xbe-sha1 x\n");
    REQUIRE_MESSAGE(recorder, err);
    recorder->state(0, 0);
    recorder.reset();
    const std::string text = read_file_text(file);
    CHECK(text.rfind("# jsrf-lockstep 1\n# xbe-sha1 x\n" + std::string(host::input::kScriptHeader) + "\n", 0) == 0);
    std::optional<Script> script = host::input::parse_script(text, err);
    CHECK_MESSAGE(script, err);
    std::filesystem::remove(file);
}
