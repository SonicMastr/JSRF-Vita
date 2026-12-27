// jet2/port/input/sdl_pads.h: the pads as SDL's events leave them, and the rear touchpad beside the first one.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <utility>

#include "sdl_pads.h"

namespace {

void press(SDL_JoystickID pad, SDL_GamepadButton button, bool down) {
    SDL_Event event = {};
    event.type = down ? SDL_EVENT_GAMEPAD_BUTTON_DOWN : SDL_EVENT_GAMEPAD_BUTTON_UP;
    event.gbutton.which = pad;
    event.gbutton.button = (Uint8)button;
    event.gbutton.down = down;
    sdlpads::watch(nullptr, &event);
}

void move(SDL_JoystickID pad, SDL_GamepadAxis axis, int value) {
    SDL_Event event = {};
    event.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
    event.gaxis.which = pad;
    event.gaxis.axis = (Uint8)axis;
    event.gaxis.value = (Sint16)value;
    sdlpads::watch(nullptr, &event);
}

void touch(SDL_EventType type, SDL_TouchID panel, SDL_FingerID finger, float x) {
    SDL_Event event = {};
    event.type = type;
    event.tfinger.touchID = panel;
    event.tfinger.fingerID = finger;
    event.tfinger.x = x;
    sdlpads::watch(nullptr, &event);
}

struct Console {
    explicit Console(int model) { sdlpads::forget(); jet2::g_model = model; }
    ~Console() { sdlpads::forget(); jet2::g_model = 0; }
};
constexpr int VITA = 0x10000, TV = 0x20000;   // SceKernelModel
constexpr int BACK = 2;                       // SDL's number for the rear touchpad

}  // namespace

TEST_CASE("a pad that nobody touches is at rest") {
    const Console vita(VITA);
    const sdlpads::Now pad = { 1, true };
    for (int i = 0; i < 21; i++) CHECK_FALSE(pad.button((SDL_GamepadButton)i));
    // (SDL_GetGamepadAxis has a trigger that was never pulled half way down on a Vita)
    for (int i = 0; i < SDL_GAMEPAD_AXIS_COUNT; i++) CHECK(pad.axis((SDL_GamepadAxis)i) == 0);
}

TEST_CASE("a button is held from SDL's event for it to the one that lets it go") {
    const Console vita(VITA);
    const sdlpads::Now pad = { 1, true };
    for (const SDL_GamepadButton b : { SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_NORTH, SDL_GAMEPAD_BUTTON_START,
                                       SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_BUTTON_DPAD_RIGHT }) {
        CAPTURE((int)b);
        press(1, b, true);
        for (int i = 0; i < 21; i++) CHECK(pad.button((SDL_GamepadButton)i) == (i == b));
        press(1, b, false);
        CHECK_FALSE(pad.button(b));
    }
}

TEST_CASE("L1 and R1 are the triggers pulled all the way, and no buttons of their own") {
    const Console tv(TV);
    const sdlpads::Now pad = { 1, true };
    press(1, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, true);
    CHECK(pad.axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER) == 32767);
    CHECK(pad.axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) == 0);
    CHECK_FALSE(pad.button(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER));   // White, Jet2's free camera
    press(1, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, false);
    CHECK(pad.axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER) == 0);

    move(1, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 8000);   // R2, pulled a little
    CHECK(pad.axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) == 8000);
    press(1, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, true);
    CHECK(pad.axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) == 32767);
    CHECK_FALSE(pad.button(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER));
}

TEST_CASE("four controllers are four pads") {
    const Console tv(TV);
    press(1, SDL_GAMEPAD_BUTTON_SOUTH, true);
    press(2, SDL_GAMEPAD_BUTTON_LEFT_STICK, true);
    move(4, SDL_GAMEPAD_AXIS_LEFTX, -99);
    press(9, SDL_GAMEPAD_BUTTON_START, true);   // none of SDL's numbers on a Vita
    CHECK(sdlpads::Now{ 1, true }.button(SDL_GAMEPAD_BUTTON_SOUTH));
    CHECK_FALSE(sdlpads::Now{ 2, false }.button(SDL_GAMEPAD_BUTTON_SOUTH));
    CHECK(sdlpads::Now{ 2, false }.button(SDL_GAMEPAD_BUTTON_LEFT_STICK));
    CHECK(sdlpads::Now{ 4, false }.axis(SDL_GAMEPAD_AXIS_LEFTX) == -99);
    CHECK(sdlpads::Now{ 3, false }.axis(SDL_GAMEPAD_AXIS_LEFTX) == 0);
    CHECK_FALSE(sdlpads::Now{ 9, false }.button(SDL_GAMEPAD_BUTTON_START));
}

TEST_CASE("the rear touchpad's halves are the first pad's sticks pressed in") {
    const Console vita(VITA);
    const sdlpads::Now pad = { 1, true }, second = { 2, false };
    const auto clicks = [](const sdlpads::Now & p) {
        return std::make_pair(p.button(SDL_GAMEPAD_BUTTON_LEFT_STICK), p.button(SDL_GAMEPAD_BUTTON_RIGHT_STICK));
    };
    touch(SDL_EVENT_FINGER_DOWN, BACK, 5, 0.2f);
    CHECK(clicks(pad) == std::make_pair(true, false));
    CHECK(clicks(second) == std::make_pair(false, false));
    CHECK_FALSE(pad.button(SDL_GAMEPAD_BUTTON_SOUTH));
    touch(SDL_EVENT_FINGER_DOWN, BACK, 6, 0.8f);
    CHECK(clicks(pad) == std::make_pair(true, true));
    touch(SDL_EVENT_FINGER_MOTION, BACK, 5, 0.6f);
    CHECK(clicks(pad) == std::make_pair(false, true));
    touch(SDL_EVENT_FINGER_UP, BACK, 5, 0.6f);
    touch(SDL_EVENT_FINGER_CANCELED, BACK, 6, 0.8f);
    CHECK(clicks(pad) == std::make_pair(false, false));
    touch(SDL_EVENT_FINGER_DOWN, 1, 7, 0.2f);   // the screen's own panel
    CHECK(clicks(pad) == std::make_pair(false, false));
}

TEST_CASE("a PlayStation TV has no rear touchpad, and its controllers' sticks press in") {
    const Console tv(TV);
    const sdlpads::Now pad = { 1, true };
    touch(SDL_EVENT_FINGER_DOWN, BACK, 5, 0.2f);
    CHECK_FALSE(pad.button(SDL_GAMEPAD_BUTTON_LEFT_STICK));
    press(1, SDL_GAMEPAD_BUTTON_LEFT_STICK, true);
    CHECK(pad.button(SDL_GAMEPAD_BUTTON_LEFT_STICK));
}

TEST_CASE("the controllers after the first are known by their ports") {
    const uint8_t alone[5] = { 2, 8, 0, 0, 0 }, two[5] = { 2, 8, 4, 0, 0 }, other[5] = { 2, 8, 0, 8, 0 };
    CHECK(sdlpads::others(alone) == 0);
    CHECK(sdlpads::others(two) != 0);
    CHECK(sdlpads::others(two) != sdlpads::others(other));
}
