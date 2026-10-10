#include "input/live_input.h"

namespace host::input {

xapi::GamepadState to_gamepad_state(const xplat_pad_state& pad) {
    xapi::GamepadState state;
    state.buttons = pad.buttons;
    for (int i = 0; i < 8; ++i) state.analog[i] = pad.analog[i];
    state.thumb_lx = pad.thumb_lx;
    state.thumb_ly = pad.thumb_ly;
    state.thumb_rx = pad.thumb_rx;
    state.thumb_ry = pad.thumb_ry;
    return state;
}

// Live input has no notion of a poll index: every poll reads the latest snapshot.
xapi::GamepadState LiveInput::state(int port, uint32_t) {
    xplat_pad_state pad{};
    xplat_input_pad_state(port, &pad);   // a neutral pad when the port is empty
    return to_gamepad_state(pad);
}

}  // namespace host::input
