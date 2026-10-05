#include "sdl/input_map.h"

namespace xplat_sdl {
namespace {

// A digital Xbox button on its analog byte (M4a-D5): pressed reads 255.
constexpr uint8_t kPressed = 255;

// XINPUT_GAMEPAD thumbsticks run from -32768 to 32767 (XDK xbox.h); a key gives full deflection.
constexpr int16_t kThumbMin = -32768;
constexpr int16_t kThumbMax = 32767;

struct DigitalButton {
    SDL_GamepadButton sdl;
    uint16_t xbox_bit;
};
constexpr DigitalButton kGamepadDigital[] = {
    {SDL_GAMEPAD_BUTTON_DPAD_UP, XPLAT_PAD_DPAD_UP},       {SDL_GAMEPAD_BUTTON_DPAD_DOWN, XPLAT_PAD_DPAD_DOWN},
    {SDL_GAMEPAD_BUTTON_DPAD_LEFT, XPLAT_PAD_DPAD_LEFT},   {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, XPLAT_PAD_DPAD_RIGHT},
    {SDL_GAMEPAD_BUTTON_START, XPLAT_PAD_START},           {SDL_GAMEPAD_BUTTON_BACK, XPLAT_PAD_BACK},
    {SDL_GAMEPAD_BUTTON_LEFT_STICK, XPLAT_PAD_LEFT_THUMB}, {SDL_GAMEPAD_BUTTON_RIGHT_STICK, XPLAT_PAD_RIGHT_THUMB},
};

struct AnalogButton {
    SDL_GamepadButton sdl;
    int xbox_index;
};
// SDL names face buttons by position; SOUTH/EAST/WEST/NORTH are where the Xbox's A/B/X/Y sit (SDL_gamepad.h).
constexpr AnalogButton kGamepadAnalog[] = {
    {SDL_GAMEPAD_BUTTON_SOUTH, XPLAT_PAD_A},          {SDL_GAMEPAD_BUTTON_EAST, XPLAT_PAD_B},
    {SDL_GAMEPAD_BUTTON_WEST, XPLAT_PAD_X},           {SDL_GAMEPAD_BUTTON_NORTH, XPLAT_PAD_Y},
    {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, XPLAT_PAD_BLACK}, {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, XPLAT_PAD_WHITE},
};

struct DigitalKey {
    SDL_Scancode key;
    uint16_t xbox_bit;
};
constexpr DigitalKey kKeyboardDigital[] = {
    {SDL_SCANCODE_UP, XPLAT_PAD_DPAD_UP},       {SDL_SCANCODE_DOWN, XPLAT_PAD_DPAD_DOWN},
    {SDL_SCANCODE_LEFT, XPLAT_PAD_DPAD_LEFT},   {SDL_SCANCODE_RIGHT, XPLAT_PAD_DPAD_RIGHT},
    {SDL_SCANCODE_RETURN, XPLAT_PAD_START},     {SDL_SCANCODE_BACKSPACE, XPLAT_PAD_BACK},
};

struct AnalogKey {
    SDL_Scancode key;
    int xbox_index;
};
constexpr AnalogKey kKeyboardAnalog[] = {
    {SDL_SCANCODE_Z, XPLAT_PAD_A},          {SDL_SCANCODE_X, XPLAT_PAD_B},
    {SDL_SCANCODE_C, XPLAT_PAD_X},          {SDL_SCANCODE_V, XPLAT_PAD_Y},
    {SDL_SCANCODE_LSHIFT, XPLAT_PAD_WHITE}, {SDL_SCANCODE_RSHIFT, XPLAT_PAD_BLACK},   // ruling R1
    {SDL_SCANCODE_Q, XPLAT_PAD_LEFT_TRIGGER}, {SDL_SCANCODE_E, XPLAT_PAD_RIGHT_TRIGGER},
};

// One stick axis from two keys: full deflection towards the key that is held; none, or both, give 0.
int16_t key_axis(bool negative_held, bool positive_held) {
    if (negative_held == positive_held) return 0;
    return negative_held ? kThumbMin : kThumbMax;
}

}  // namespace

uint8_t trigger_to_analog(int16_t sdl_trigger) {
    if (sdl_trigger <= 0) return 0;
    return uint8_t(int32_t(sdl_trigger) * 255 / 32767);
}

int16_t stick_y_to_xbox(int16_t sdl_y) {
    if (sdl_y == kThumbMin) return kThumbMax;   // -(-32768) does not fit in 16 bits
    return int16_t(-sdl_y);
}

xplat_pad_state gamepad_pad_state(const GamepadReading& reading) {
    xplat_pad_state state{};
    for (const DigitalButton& b : kGamepadDigital)
        if (reading.buttons[b.sdl]) state.buttons = uint16_t(state.buttons | b.xbox_bit);
    for (const AnalogButton& b : kGamepadAnalog)
        if (reading.buttons[b.sdl]) state.analog[b.xbox_index] = kPressed;
    state.analog[XPLAT_PAD_LEFT_TRIGGER] = trigger_to_analog(reading.axes[SDL_GAMEPAD_AXIS_LEFT_TRIGGER]);
    state.analog[XPLAT_PAD_RIGHT_TRIGGER] = trigger_to_analog(reading.axes[SDL_GAMEPAD_AXIS_RIGHT_TRIGGER]);
    state.thumb_lx = reading.axes[SDL_GAMEPAD_AXIS_LEFTX];
    state.thumb_ly = stick_y_to_xbox(reading.axes[SDL_GAMEPAD_AXIS_LEFTY]);
    state.thumb_rx = reading.axes[SDL_GAMEPAD_AXIS_RIGHTX];
    state.thumb_ry = stick_y_to_xbox(reading.axes[SDL_GAMEPAD_AXIS_RIGHTY]);
    return state;
}

xplat_pad_state keyboard_pad_state(const bool* key_down) {
    xplat_pad_state state{};
    for (const DigitalKey& k : kKeyboardDigital)
        if (key_down[k.key]) state.buttons = uint16_t(state.buttons | k.xbox_bit);
    for (const AnalogKey& k : kKeyboardAnalog)
        if (key_down[k.key]) state.analog[k.xbox_index] = kPressed;
    state.thumb_lx = key_axis(key_down[SDL_SCANCODE_A], key_down[SDL_SCANCODE_D]);
    state.thumb_ly = key_axis(key_down[SDL_SCANCODE_S], key_down[SDL_SCANCODE_W]);   // W is up: positive
    state.thumb_rx = key_axis(key_down[SDL_SCANCODE_J], key_down[SDL_SCANCODE_L]);
    state.thumb_ry = key_axis(key_down[SDL_SCANCODE_K], key_down[SDL_SCANCODE_I]);   // I is up: positive
    return state;
}

}  // namespace xplat_sdl
