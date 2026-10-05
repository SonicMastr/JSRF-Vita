// xplat input (spec M4a §4.1, M4a-D5 to D8). The first cases check the pure SDL -> Xbox mapping
// (libs/xplat/src/sdl/input_map.h) without devices; the others drive the real SDL path on a hidden window: a virtual
// SDL gamepad (SDL_AttachVirtualJoystick) and key events pushed with SDL_PushEvent (spec M4a §1 criterion 3, risk
// M4a-R2). Those skip, with a message, where SDL cannot start its video or gamepad subsystem.
#include <SDL3/SDL.h>
#include <doctest/doctest.h>
#include <xplat/xplat.h>

#include <array>
#include <cstdint>

#include "sdl/input_map.h"

using xplat_sdl::GamepadReading;

TEST_CASE("trigger_to_analog maps SDL's 0..32767 trigger to the Xbox's 0..255 byte, rounding down") {
    CHECK(xplat_sdl::trigger_to_analog(0) == 0);
    CHECK(xplat_sdl::trigger_to_analog(-5) == 0);       // never below 0
    CHECK(xplat_sdl::trigger_to_analog(32767) == 255);  // fully pressed
    CHECK(xplat_sdl::trigger_to_analog(16384) == 127);  // 16384 * 255 / 32767 = 127.50
    CHECK(xplat_sdl::trigger_to_analog(129) == 1);      // 129 * 255 / 32767 = 1.004
    CHECK(xplat_sdl::trigger_to_analog(128) == 0);      // 128 * 255 / 32767 = 0.996
}

TEST_CASE("stick_y_to_xbox turns SDL's downward Y into the Xbox's upward Y") {
    CHECK(xplat_sdl::stick_y_to_xbox(0) == 0);
    CHECK(xplat_sdl::stick_y_to_xbox(-32768) == 32767);   // full up; +32768 does not fit in 16 bits
    CHECK(xplat_sdl::stick_y_to_xbox(32767) == -32767);   // full down
    CHECK(xplat_sdl::stick_y_to_xbox(-100) == 100);
    CHECK(xplat_sdl::stick_y_to_xbox(1) == -1);
}

TEST_CASE("gamepad_pad_state follows the pad map of M4a-D5") {
    GamepadReading r{};
    r.buttons[SDL_GAMEPAD_BUTTON_SOUTH] = true;           // A
    r.buttons[SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER] = true;  // Black
    r.buttons[SDL_GAMEPAD_BUTTON_LEFT_SHOULDER] = true;   // White
    r.buttons[SDL_GAMEPAD_BUTTON_START] = true;
    r.buttons[SDL_GAMEPAD_BUTTON_DPAD_LEFT] = true;
    r.buttons[SDL_GAMEPAD_BUTTON_LEFT_STICK] = true;
    r.buttons[SDL_GAMEPAD_BUTTON_GUIDE] = true;           // the Xbox pad has no guide button: ignored
    r.axes[SDL_GAMEPAD_AXIS_LEFTX] = -20000;
    r.axes[SDL_GAMEPAD_AXIS_LEFTY] = -32768;              // SDL: full up
    r.axes[SDL_GAMEPAD_AXIS_RIGHTX] = 32767;
    r.axes[SDL_GAMEPAD_AXIS_RIGHTY] = 1000;               // SDL: a little down
    r.axes[SDL_GAMEPAD_AXIS_LEFT_TRIGGER] = 32767;
    r.axes[SDL_GAMEPAD_AXIS_RIGHT_TRIGGER] = 0;
    const xplat_pad_state s = xplat_sdl::gamepad_pad_state(r);
    CHECK(s.buttons == (XPLAT_PAD_START | XPLAT_PAD_DPAD_LEFT | XPLAT_PAD_LEFT_THUMB));   // 0x0054
    CHECK(s.analog[XPLAT_PAD_A] == 255);
    CHECK(s.analog[XPLAT_PAD_B] == 0);
    CHECK(s.analog[XPLAT_PAD_X] == 0);
    CHECK(s.analog[XPLAT_PAD_Y] == 0);
    CHECK(s.analog[XPLAT_PAD_BLACK] == 255);
    CHECK(s.analog[XPLAT_PAD_WHITE] == 255);
    CHECK(s.analog[XPLAT_PAD_LEFT_TRIGGER] == 255);
    CHECK(s.analog[XPLAT_PAD_RIGHT_TRIGGER] == 0);
    CHECK(s.thumb_lx == -20000);
    CHECK(s.thumb_ly == 32767);
    CHECK(s.thumb_rx == 32767);
    CHECK(s.thumb_ry == -1000);
}

TEST_CASE("keyboard_pad_state follows the key map of M4a-D5 (White/Black on the Shift keys, plan ruling R1)") {
    std::array<bool, SDL_SCANCODE_COUNT> keys{};
    xplat_pad_state s = xplat_sdl::keyboard_pad_state(keys.data());
    CHECK(s.buttons == 0);
    for (uint8_t a : s.analog) CHECK(a == 0);
    CHECK(s.thumb_lx == 0);

    keys[SDL_SCANCODE_RETURN] = keys[SDL_SCANCODE_BACKSPACE] = keys[SDL_SCANCODE_UP] = keys[SDL_SCANCODE_RIGHT] = true;
    s = xplat_sdl::keyboard_pad_state(keys.data());
    CHECK(s.buttons == (XPLAT_PAD_START | XPLAT_PAD_BACK | XPLAT_PAD_DPAD_UP | XPLAT_PAD_DPAD_RIGHT));   // 0x0039

    keys = {};
    keys[SDL_SCANCODE_DOWN] = keys[SDL_SCANCODE_LEFT] = true;
    CHECK(xplat_sdl::keyboard_pad_state(keys.data()).buttons == (XPLAT_PAD_DPAD_DOWN | XPLAT_PAD_DPAD_LEFT));

    keys = {};
    for (SDL_Scancode c : {SDL_SCANCODE_Z, SDL_SCANCODE_X, SDL_SCANCODE_C, SDL_SCANCODE_V, SDL_SCANCODE_LSHIFT,
                           SDL_SCANCODE_RSHIFT, SDL_SCANCODE_Q, SDL_SCANCODE_E})
        keys[c] = true;
    s = xplat_sdl::keyboard_pad_state(keys.data());
    CHECK(s.buttons == 0);
    CHECK(s.analog[XPLAT_PAD_A] == 255);              // Z
    CHECK(s.analog[XPLAT_PAD_B] == 255);              // X
    CHECK(s.analog[XPLAT_PAD_X] == 255);              // C
    CHECK(s.analog[XPLAT_PAD_Y] == 255);              // V
    CHECK(s.analog[XPLAT_PAD_WHITE] == 255);          // Left Shift
    CHECK(s.analog[XPLAT_PAD_BLACK] == 255);          // Right Shift
    CHECK(s.analog[XPLAT_PAD_LEFT_TRIGGER] == 255);   // Q
    CHECK(s.analog[XPLAT_PAD_RIGHT_TRIGGER] == 255);  // E

    keys = {};
    keys[SDL_SCANCODE_W] = keys[SDL_SCANCODE_D] = keys[SDL_SCANCODE_I] = keys[SDL_SCANCODE_J] = true;
    s = xplat_sdl::keyboard_pad_state(keys.data());
    CHECK(s.thumb_ly == 32767);    // W: left stick up
    CHECK(s.thumb_lx == 32767);    // D: left stick right
    CHECK(s.thumb_ry == 32767);    // I: right stick up
    CHECK(s.thumb_rx == -32768);   // J: right stick left

    keys = {};
    keys[SDL_SCANCODE_A] = keys[SDL_SCANCODE_S] = keys[SDL_SCANCODE_K] = keys[SDL_SCANCODE_L] = true;
    s = xplat_sdl::keyboard_pad_state(keys.data());
    CHECK(s.thumb_lx == -32768);   // A: left stick left
    CHECK(s.thumb_ly == -32768);   // S: left stick down
    CHECK(s.thumb_ry == -32768);   // K: right stick down
    CHECK(s.thumb_rx == 32767);    // L: right stick right
    CHECK(s.analog[XPLAT_PAD_WHITE] == 0);   // A and S are the stick, not White/Black (ruling R1)
    CHECK(s.analog[XPLAT_PAD_BLACK] == 0);

    keys = {};
    keys[SDL_SCANCODE_A] = keys[SDL_SCANCODE_D] = true;   // opposite keys cancel
    CHECK(xplat_sdl::keyboard_pad_state(keys.data()).thumb_lx == 0);
}

TEST_CASE("xplat input reports nothing before xplat_input_init and for ports out of range") {
    CHECK(xplat_input_connected_mask() == 0);
    xplat_pad_state s{};
    s.buttons = 0xFFFF;
    CHECK(xplat_input_pad_state(0, &s) == 0);
    CHECK(s.buttons == 0);   // a neutral state, not the caller's leftovers
    CHECK(xplat_input_pad_state(4, &s) == 0);
    CHECK(xplat_input_pad_state(-1, &s) == 0);
    CHECK(xplat_input_port_generation(4) == 0);
    xplat_input_rumble(7, 1, 1);   // ignored, no crash
}

namespace {

// A hidden window and xplat input, set up as jsrf.exe does it: the window first, then input, on this thread.
struct InputSession {
    xplat_window* window = nullptr;
    bool gamepads = false;
    InputSession() {
        window = xplat_window_create("jsrf input test", 64, 48, 1);
        if (window) gamepads = xplat_input_init() == 1;
    }
    ~InputSession() {
        if (!window) return;
        xplat_input_shutdown();
        xplat_window_destroy(window);
    }
    InputSession(const InputSession&) = delete;
    InputSession& operator=(const InputSession&) = delete;
};

// What SDL queues when a key goes down or up while the window has focus.
void push_key(SDL_Scancode code, bool down) {
    SDL_Event e{};
    e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    e.key.scancode = code;
    e.key.down = down;
    REQUIRE(SDL_PushEvent(&e));
}

// The number of gamepads SDL sees (0 when its gamepad subsystem is not running).
int gamepads_present() {
    int count = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&count);
    const int present = ids ? count : 0;
    SDL_free(ids);
    return present;
}

std::array<uint32_t, XPLAT_INPUT_PORTS> generations() {
    std::array<uint32_t, XPLAT_INPUT_PORTS> g{};
    for (int port = 0; port < XPLAT_INPUT_PORTS; ++port) g[size_t(port)] = xplat_input_port_generation(port);
    return g;
}

// The port whose generation differs from `before`: the one a device just arrived on or left. -1 if none.
int changed_port(const std::array<uint32_t, XPLAT_INPUT_PORTS>& before) {
    for (int port = 0; port < XPLAT_INPUT_PORTS; ++port)
        if (xplat_input_port_generation(port) != before[size_t(port)]) return port;
    return -1;
}

// The virtual gamepad's motors (its SDL_VirtualJoystickDesc::Rumble callback).
uint16_t g_rumble_low = 0, g_rumble_high = 0;
bool SDLCALL record_rumble(void*, Uint16 low, Uint16 high) {
    g_rumble_low = low;
    g_rumble_high = high;
    return true;
}

}  // namespace

TEST_CASE("xplat input: the keyboard drives port 0 through pushed key events") {
    InputSession session;
    if (!session.window) {
        MESSAGE("no SDL video (", xplat_last_error(), "); skipping");
        return;
    }
    xplat_pump_events();
    if (gamepads_present() > 0) {
        MESSAGE("a gamepad is plugged in, so it has port 0 and the keyboard has none (M4a-D6); skipping");
        return;
    }
    CHECK((xplat_input_connected_mask() & 1u) != 0);   // the keyboard is port 0
    push_key(SDL_SCANCODE_RETURN, true);
    push_key(SDL_SCANCODE_Z, true);
    push_key(SDL_SCANCODE_W, true);
    xplat_pump_events();
    xplat_pad_state s{};
    REQUIRE(xplat_input_pad_state(0, &s) == 1);
    CHECK(s.buttons == XPLAT_PAD_START);
    CHECK(s.analog[XPLAT_PAD_A] == 255);
    CHECK(s.thumb_ly == 32767);

    push_key(SDL_SCANCODE_RETURN, false);
    push_key(SDL_SCANCODE_Z, false);
    push_key(SDL_SCANCODE_W, false);
    xplat_pump_events();
    REQUIRE(xplat_input_pad_state(0, &s) == 1);
    CHECK(s.buttons == 0);
    CHECK(s.analog[XPLAT_PAD_A] == 0);
    CHECK(s.thumb_ly == 0);
}

TEST_CASE("xplat input: a virtual SDL gamepad takes a port, reaches the snapshot, rumbles and leaves") {
    InputSession session;
    if (!session.window || !session.gamepads) {
        MESSAGE("no SDL video or gamepad subsystem (", xplat_last_error(), "); skipping");
        return;
    }
    xplat_pump_events();
    const std::array<uint32_t, XPLAT_INPUT_PORTS> before_attach = generations();

    // A gamepad-type virtual joystick with every gamepad button and axis: SDL maps button i to SDL_GamepadButton i and
    // axis i to SDL_GamepadAxis i when the masks are left 0 (external/SDL/src/joystick/virtual/SDL_virtualjoystick.c).
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.name = "jsrf virtual pad";
    desc.Rumble = &record_rumble;
    const SDL_JoystickID id = SDL_AttachVirtualJoystick(&desc);
    REQUIRE_MESSAGE(id != 0, SDL_GetError());
    SDL_Joystick* joystick = SDL_OpenJoystick(id);   // a second reference; xplat opened it as a gamepad
    REQUIRE(joystick);
    xplat_pump_events();

    const int port = changed_port(before_attach);
    REQUIRE_MESSAGE(port >= 0, "the virtual gamepad got no port");
    CHECK((xplat_input_connected_mask() & (1u << port)) != 0);
    const std::array<uint32_t, XPLAT_INPUT_PORTS> after_attach = generations();

    REQUIRE(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH, true));
    REQUIRE(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_START, true));
    REQUIRE(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFTY, -32768));          // full up
    REQUIRE(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 32767));   // fully pressed
    xplat_pump_events();   // SDL_PollEvent applies virtual input (SDL_UpdateJoysticks), then the snapshot is taken
    xplat_pad_state s{};
    REQUIRE(xplat_input_pad_state(port, &s) == 1);
    CHECK(s.buttons == XPLAT_PAD_START);
    CHECK(s.analog[XPLAT_PAD_A] == 255);
    CHECK(s.thumb_ly == 32767);
    CHECK(s.analog[XPLAT_PAD_RIGHT_TRIGGER] == 255);
    CHECK(s.analog[XPLAT_PAD_LEFT_TRIGGER] == 0);   // a virtual trigger rests at SDL_JOYSTICK_AXIS_MIN: SDL reports 0

    xplat_input_rumble(port, 0x1234, 0x5678);
    xplat_pump_events();   // rumble is applied on this (the window's) thread, plan ruling R7
    CHECK(g_rumble_low == 0x1234);
    CHECK(g_rumble_high == 0x5678);

    SDL_CloseJoystick(joystick);
    REQUIRE(SDL_DetachVirtualJoystick(id));
    xplat_pump_events();
    CHECK(xplat_input_port_generation(port) == after_attach[size_t(port)] + 1);
    if (port == 0)
        CHECK((xplat_input_connected_mask() & 1u) != 0);   // the keyboard has port 0 again (M4a-D6)
    else
        CHECK((xplat_input_connected_mask() & (1u << port)) == 0);
}
