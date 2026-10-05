#pragma once
// Plays an input script (spec M4a §4.2, M4a-D3): each port's state comes from the last line at or before the poll
// index XInputGetState asks for. Every port the script names is connected from the start; a disconnect line unplugs
// its port before that poll (plan ruling R3).
#include <array>
#include <vector>

#include "input/script.h"

namespace host::input {

class ScriptInput final : public xapi::InputSource {
public:
    explicit ScriptInput(const Script& script);

    uint32_t connected_mask() override;
    // Poll indices for a port only grow (XInputGetState asks for 0, 1, 2, ...).
    xapi::GamepadState state(int port, uint32_t poll_index) override;
    void rumble(int, uint16_t, uint16_t) override {}   // a script has no motors

private:
    struct PortScript {
        bool named = false;                  // the script has a line for this port
        std::vector<ScriptLine> changes;     // its state lines, in poll order
        bool has_disconnect = false;
        uint32_t disconnect_poll = 0;
        size_t next_change = 0;              // the first change not applied yet
        xapi::GamepadState current;          // the state in force
        uint32_t polls_done = 0;             // polls served: the last poll index + 1
    };
    std::array<PortScript, kPorts> ports_;
};

}  // namespace host::input
