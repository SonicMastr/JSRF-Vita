// The Vita's one pad, read straight from SceCtrl into Jet2's pads::State (input_patches.py puts it in host/pads.cpp).
//
// Jet2 reads a pad through SDL: some twenty SDL_GetGamepadButton and SDL_GetGamepadAxis calls a read, each taking SDL's
// joystick lock and looking the pad up in hash tables. Here one sceCtrlPeekBufferPositive2 call gives the same State
// for the same bytes (tests/profile/test_vita_pad.cpp): the buttons as SDL's mapping of "PSVita Controller" has them
// (SDL_gamepad_db.h), the sticks and triggers on the curve of SDL's Vita driver (SDL_sysjoystick.c, SDL 3.4.16, zlib
// licence).
//
// L and R differ from SDL's mapping on purpose. SDL has them as the bumpers, which Jet2 reads as the Xbox pad's White
// and Black: its free camera and its hidden HUD, which the game itself has not. The Xbox pad's triggers, which the game
// plays with, were out of reach. Here L and R are those triggers, and no button is White or Black.
//
// The Vita's sticks do not press in, so the rear touchpad stands for that: a finger on its left half is L3, on its
// right half R3. SDL reads that panel too (its touch device "Back"), but only when its events are pumped, once a frame,
// and its answer is a list from the heap; one sceTouchPeek beside the buttons' peek is as new as they are.
//
// The SDK's Input/Output Devices guide, "Controller": a Peek neither blocks nor consumes samples (a Read does both);
// port 0 is the Vita's pad, and on PlayStation TV controller 1 with the remote; the "2" functions report L and R as L1
// and R1, as SDL read them.
#pragma once
#include "pads.h"
#include <stdint.h>
#ifdef __vita__
#include <psp2/ctrl.h>
#include <psp2/touch.h>
#endif

namespace vitapad {

// What the game is given comes from these members of SceCtrlData.
struct Sample {
    uint32_t buttons;                    // SCE_CTRL_ bits
    uint8_t lx, ly, rx, ry, lt, rt;      // sticks 0 to 255, centre 128; triggers 0 to 255
};

// The sticks' clicks, as SCE_CTRL_ bits, for the fingers on the rear touchpad: x is each one's place on the panel. Its
// left is the left of the player who holds the Vita: the panel's smallest x lies at its right seen from behind (the
// SDK's Touch Overview, on minAaX), and so behind the left of the screen.
inline uint32_t rear_buttons(const int16_t * x, uint32_t fingers, int middle) {
    uint32_t buttons = 0;
    for (uint32_t i = 0; i < fingers; i++) buttons |= x[i] < middle ? 0x0002 : 0x0004;   // SCE_CTRL_L3, SCE_CTRL_R3
    return buttons;
}

// SDL's joystick axis for a byte: an S curve from -32767 at 0 through 0 at 127 and 128 to 32767 at 255.
inline int axis(uint8_t raw) {
    const bool low = raw < 128;
    const float t = (float)(low ? 127 - raw : raw - 128) / 127.0f;
    // SDL's Bezier with control points (0, 0, 32767, 32767), each lerp truncated as SDL truncates it
    const int bc = (int)(32767 * t);
    const int abbc = (int)(bc * t);
    const int bccd = bc + (int)((32767 - bc) * t);
    const int value = abbc + (int)((bccd - abbc) * t);
    return low ? -value : value;
}

// A trigger as SDL's gamepad layer scales the joystick's whole range (to 0..32767), then as pads.cpp makes it a byte.
inline uint8_t trigger(uint8_t raw) {
    const int pressed = (int)((float)(axis(raw) + 32768) / 65535 * 32767);
    return (uint8_t)(pressed <= 0 ? 0 : pressed * 255 / 32767);
}

// A stick's second axis: down for SceCtrl and SDL, up for the game.
inline short upward(uint8_t raw) {
    const int value = -axis(raw);
    return (short)(value > 32767 ? 32767 : value);
}

inline pads::State state(const Sample & sample) {
    // SCE_CTRL_ values (psp2common/ctrl.h); read() asserts them
    static const struct { uint32_t bit; int button; } map[] = {
        { 0x4000, pads::A }, { 0x2000, pads::B }, { 0x8000, pads::X }, { 0x1000, pads::Y },
        { 0x0001, pads::BACK }, { 0x0008, pads::START },
        { 0x0002, pads::L3 }, { 0x0004, pads::R3 }, { 0x0010, pads::UP }, { 0x0040, pads::DOWN },
        { 0x0080, pads::LEFT }, { 0x0020, pads::RIGHT } };
    pads::State p = {};
    p.connected = true;
    for (const auto & m : map)
        if (sample.buttons & m.bit) p.buttons |= 1 << m.button;
    // L and R are buttons, so pulled all the way or not at all; L2 and R2 are a wireless controller's (PlayStation TV)
    p.lt = sample.buttons & 0x0400 ? 255 : trigger(sample.lt);   // SCE_CTRL_L1
    p.rt = sample.buttons & 0x0800 ? 255 : trigger(sample.rt);   // SCE_CTRL_R1
    if (p.lt > 85) p.buttons |= 1 << pads::LT;   // (down past a third, as pads.cpp)
    if (p.rt > 85) p.buttons |= 1 << pads::RT;
    p.lx = (short)axis(sample.lx);
    p.ly = upward(sample.ly);
    p.rx = (short)axis(sample.rx);
    p.ry = upward(sample.ry);
    return p;
}

#ifdef __vita__
static_assert(SCE_CTRL_CROSS == 0x4000 && SCE_CTRL_CIRCLE == 0x2000 && SCE_CTRL_SQUARE == 0x8000
              && SCE_CTRL_TRIANGLE == 0x1000 && SCE_CTRL_L1 == 0x0400 && SCE_CTRL_R1 == 0x0800
              && SCE_CTRL_SELECT == 0x0001 && SCE_CTRL_START == 0x0008 && SCE_CTRL_L3 == 0x0002
              && SCE_CTRL_R3 == 0x0004 && SCE_CTRL_UP == 0x0010 && SCE_CTRL_DOWN == 0x0040
              && SCE_CTRL_LEFT == 0x0080 && SCE_CTRL_RIGHT == 0x0020, "state()'s table");

inline int s_rear_middle = 960;   // of the rear touchpad's x, 0 to 1919 (Touch Overview); start() asks the panel

// The sticks over their wide range, as SDL's joystick driver set them, and the rear touchpad on (a panel is off until
// it is asked for). Called before the game reads (pads::Start).
inline void start() {
    static bool started;
    if (started) return;
    started = true;
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG_WIDE);
    sceCtrlSetSamplingModeExt(SCE_CTRL_MODE_ANALOG_WIDE);
    sceTouchSetSamplingState(SCE_TOUCH_PORT_BACK, SCE_TOUCH_SAMPLING_STATE_START);
    SceTouchPanelInfo panel;
    if (sceTouchGetPanelInfo(SCE_TOUCH_PORT_BACK, &panel) >= 0 && panel.maxAaX > panel.minAaX)
        s_rear_middle = (panel.minAaX + panel.maxAaX + 1) / 2;
}

// The rear touchpad's part of the buttons now. A touch the system has for itself, under one of its dialogs or menus, is
// none of the game's.
inline uint32_t rear_now() {
    constexpr uint32_t kIntercepted = 0x00010000;   // SCE_TOUCH_STATUS_INTERCEPTED, which psp2/touch.h leaves out
    SceTouchData touch;
    if (sceTouchPeek(SCE_TOUCH_PORT_BACK, &touch, 1) <= 0 || (touch.status & kIntercepted)) return 0;
    int16_t x[SCE_TOUCH_MAX_REPORT];
    uint32_t fingers = 0;
    for (uint32_t i = 0; i < touch.reportNum && i < SCE_TOUCH_MAX_REPORT; i++)
        if (!(touch.report[i].info & SCE_TOUCH_REPORT_INFO_HIDE_UPPER_LAYER)) x[fingers++] = touch.report[i].x;
    return rear_buttons(x, fingers, s_rear_middle);
}

// The pad of a port now. Ports 1 to 3 are empty without a call. A failed peek leaves the last sample, as SDL did.
inline pads::State read(int port) {
    if (port != 0) return pads::State();
    static SceCtrlData data;
    static bool sampled;
    if (sceCtrlPeekBufferPositive2(0, &data, 1) >= 0) sampled = true;
    if (!sampled) return pads::State();
    return state({ data.buttons | rear_now(), data.lx, data.ly, data.rx, data.ry, data.lt, data.rt });
}
#endif

}  // namespace vitapad
