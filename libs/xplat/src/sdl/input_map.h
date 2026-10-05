#pragma once
// SDL gamepad and keyboard terms -> the Xbox pad (spec M4a-D5, amended by plan ruling R1; umbrella §7.3). Pure
// functions without SDL calls, so the unit tests check the map without devices.
#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_scancode.h>

#include <cstdint>

#include "xplat/xplat.h"

namespace xplat_sdl {

// One reading of an SDL gamepad: every button and axis as SDL_GetGamepadButton / SDL_GetGamepadAxis report them.
struct GamepadReading {
    bool buttons[SDL_GAMEPAD_BUTTON_COUNT] = {};
    int16_t axes[SDL_GAMEPAD_AXIS_COUNT] = {};
};

// SDL reports a trigger from 0 (released) to 32767 (SDL_gamepad.h, SDL_GetGamepadAxis); the Xbox analog byte runs
// from 0 to 255. Rounds down, so only a fully pressed trigger reads 255.
uint8_t trigger_to_analog(int16_t sdl_trigger);

// SDL's stick Y grows downwards, the Xbox's upwards (XINPUT_GAMEPAD). Full up (-32768) becomes 32767.
int16_t stick_y_to_xbox(int16_t sdl_y);

// M4a-D5: A/B/X/Y -> the analog bytes A/B/X/Y (0 or 255); right/left shoulder -> Black/White (255); triggers -> the
// analog LT/RT bytes; START, BACK, the D-pad and the stick clicks -> wButtons; sticks direct, Y flipped.
xplat_pad_state gamepad_pad_state(const GamepadReading& reading);

// The keyboard pad (M4a-D5, ruling R1): arrows = D-pad, Enter = START, Backspace = BACK, Z/X/C/V = A/B/X/Y,
// Left Shift/Right Shift = White/Black, Q/E = LT/RT, WASD = left stick, IJKL = right stick (full deflection).
// key_down has SDL_SCANCODE_COUNT entries, true for a key that is held.
xplat_pad_state keyboard_pad_state(const bool* key_down);

}  // namespace xplat_sdl
