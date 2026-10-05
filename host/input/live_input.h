#pragma once
// Live input (spec M4a-D3, D5, D6): SDL gamepads and the keyboard, read from xplat's per-port snapshots. The game's
// thread calls it; xplat publishes the snapshots from the main thread's event pump (M4a-D7).
#include <xplat/xplat.h>

#include "input/script.h"

namespace host::input {

// An xplat pad in the xapi terms the XPP functions use; the fields are the same Xbox values.
xapi::GamepadState to_gamepad_state(const xplat_pad_state& pad);

class LiveInput final : public xapi::InputSource {
public:
    uint32_t connected_mask() override { return xplat_input_connected_mask(); }
    uint32_t port_generation(int port) override { return xplat_input_port_generation(port); }
    xapi::GamepadState state(int port, uint32_t poll_index) override;
    void rumble(int port, uint16_t left, uint16_t right) override { xplat_input_rumble(port, left, right); }
};

}  // namespace host::input
