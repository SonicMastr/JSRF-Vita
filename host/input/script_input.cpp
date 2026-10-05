#include "input/script_input.h"

namespace host::input {

ScriptInput::ScriptInput(const Script& script) {
    for (const ScriptLine& line : script.lines) {
        PortScript& port = ports_[size_t(line.port)];
        port.named = true;
        if (line.disconnect) {
            port.has_disconnect = true;
            port.disconnect_poll = line.poll;
        } else {
            port.changes.push_back(line);   // parse_script guarantees poll order within a port
        }
    }
}

uint32_t ScriptInput::connected_mask() {
    uint32_t mask = 0;
    for (int index = 0; index < kPorts; ++index) {
        const PortScript& port = ports_[size_t(index)];
        const bool unplugged = port.has_disconnect && port.polls_done >= port.disconnect_poll;
        if (port.named && !unplugged) mask |= 1u << index;
    }
    return mask;
}

xapi::GamepadState ScriptInput::state(int port_index, uint32_t poll_index) {
    if (port_index < 0 || port_index >= kPorts) return {};
    PortScript& port = ports_[size_t(port_index)];
    while (port.next_change < port.changes.size() && port.changes[port.next_change].poll <= poll_index) {
        port.current = port.changes[port.next_change].state;
        ++port.next_change;
    }
    if (poll_index + 1 > port.polls_done) port.polls_done = poll_index + 1;
    return port.current;
}

}  // namespace host::input
