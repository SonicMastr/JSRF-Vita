// The controllers' state, from SDL3's events (input_patches.py puts it in host/pads.cpp).
//
// Jet2's pads.cpp opens SDL's gamepads, gives each one of the game's four ports, reads them and passes the rumble on,
// and all of that is left as it is. Only its some twenty questions a read, which button is held and how far an axis
// is, are answered here: each one takes SDL's lock and looks the pad up, 0.9 ms a tick on a Vita. SDL also sends an
// event when one of them changes, while it updates the pads (pads.cpp's Refresh), and those events are what is kept
// here. So a trigger that was never touched is not down either: SDL's Vita driver says nothing of it, and
// SDL_GetGamepadAxis then answers half.
//
// L1 and R1 are the Xbox pad's triggers, as L2 and R2 are: on a Vita they are its only two. SDL has them as the
// bumpers, which Jet2 reads as White and Black: its free camera and its hidden HUD, which the game itself has not.
//
// A Vita's sticks do not press in, so the rear touchpad stands for that: a finger on its left half is L3, on its right
// half R3. It is SDL's touch device 2, "Back" (SDL_vitatouch.c), and x grows from the player's left.
#pragma once
#include <SDL3/SDL.h>
#include <stdint.h>
#include <string.h>

#include "console.h"
#ifdef __vita__
#include <psp2/ctrl.h>
#endif

namespace sdlpads {

constexpr SDL_JoystickID PADS = 4;   // SDL numbers the Vita's pads 1 to 4 (SDL_sysjoystick.c)
constexpr SDL_TouchID BACK = 2;
constexpr int FINGERS = 8;           // SCE_TOUCH_MAX_REPORT

struct Pad {
    uint32_t held;   // 1 << SDL_GamepadButton
    Sint16 axis[SDL_GAMEPAD_AXIS_COUNT];
};
struct Finger {
    SDL_FingerID id;   // SDL's begin at 1; 0 is none
    float x;           // 0 to 1
};

inline Pad s_pads[PADS + 1];
inline Finger s_fingers[FINGERS];

inline void forget() {
    memset(s_pads, 0, sizeof s_pads);
    memset(s_fingers, 0, sizeof s_fingers);
}

inline void touched(const SDL_TouchFingerEvent & finger, bool down) {
    Finger * place = nullptr;
    for (Finger & f : s_fingers) {
        if (f.id == finger.fingerID) {
            place = &f;
            break;
        }
        if (!f.id && !place) place = &f;
    }
    if (place) *place = down ? Finger{ finger.fingerID, finger.x } : Finger{};
}

// SDL calls it for every event as it is made (SDL_AddEventWatch), on the thread that updates the pads: the game's.
inline bool SDLCALL watch(void *, SDL_Event * event) {
    switch (event->type) {
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        if (event->gbutton.which <= PADS && event->gbutton.button < 32) {
            uint32_t & held = s_pads[event->gbutton.which].held;
            const uint32_t bit = 1u << event->gbutton.button;
            held = event->gbutton.down ? held | bit : held & ~bit;
        }
        break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        if (event->gaxis.which <= PADS && event->gaxis.axis < SDL_GAMEPAD_AXIS_COUNT)
            s_pads[event->gaxis.which].axis[event->gaxis.axis] = event->gaxis.value;
        break;
    case SDL_EVENT_FINGER_DOWN:
    case SDL_EVENT_FINGER_MOTION:
    case SDL_EVENT_FINGER_UP:
    case SDL_EVENT_FINGER_CANCELED:
        if (event->tfinger.touchID == BACK)
            touched(event->tfinger, event->type == SDL_EVENT_FINGER_DOWN || event->type == SDL_EVENT_FINGER_MOTION);
        break;
    }
    return true;
}

// What Jet2's read asks of the pad with this number, in place of SDL_GetGamepadButton and SDL_GetGamepadAxis. The first
// player's pad has the rear touchpad beside it.
struct Now {
    SDL_JoystickID id;
    bool first;

    bool held(SDL_GamepadButton which) const { return id <= PADS && (s_pads[id].held >> which & 1); }

    bool button(SDL_GamepadButton which) const {
        const bool left = which == SDL_GAMEPAD_BUTTON_LEFT_STICK, right = which == SDL_GAMEPAD_BUTTON_RIGHT_STICK;
        if (which == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER || which == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) return false;
        if (first && (left || right) && !jet2::on_tv())
            for (const Finger & f : s_fingers)
                if (f.id && left == (f.x < 0.5f)) return true;
        return held(which);
    }

    int axis(SDL_GamepadAxis which) const {
        if (which == SDL_GAMEPAD_AXIS_LEFT_TRIGGER && held(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER)) return 32767;
        if (which == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER && held(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER)) return 32767;
        return id <= PADS ? s_pads[id].axis[which] : 0;
    }
};

// The controllers beside the first, a bit for each of the ports 2 to 4 that has one (0 is SCE_CTRL_TYPE_UNPAIRED).
inline uint32_t others(const uint8_t port[5]) {
    uint32_t found = 0;
    for (int i = 2; i <= 4; i++)
        if (port[i]) found |= 1u << i;
    return found;
}

#ifdef __vita__
// Whether a controller beside the first came or went since the last time asked. SDL's Vita driver counts them only when
// it starts (VITA_JoystickInit, by the same call; its VITA_JoystickDetect is empty), so pads.cpp starts it again then,
// with nothing held. The driver takes them for ports 2, 3, 4 without a gap.
inline bool controllers_changed() {
    static uint32_t before;
    static bool asked;
    SceCtrlPortInfo info = {};
    if (sceCtrlGetControllerPortInfo(&info) < 0) return false;
    const uint32_t now = others(info.port);
    const bool changed = asked && now != before;
    asked = true;
    before = now;
    if (changed) forget();
    return changed;
}
#endif

}  // namespace sdlpads
