#pragma once
// Records what another input source gives the game (spec M4a §4.2, M4a-D3, criterion 2): one script line per change,
// so a recording is a valid input script. Plan ruling R4: each port's first poll is written even when neutral, then
// every change, and a disconnect at the poll after the last one served. A port that comes back after a disconnect is
// not recorded again (scripts cannot reconnect, ruling R3), nor is a device swap on a connected port.
#include <array>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>

#include "input/script.h"

namespace host::input {

class RecordingInput final : public xapi::InputSource {
public:
    // Creates (or empties) `file` and writes kScriptHeader. nullptr with err set when the file cannot be created.
    // `preamble` (the lockstep header's two comment lines, spec M4b-D9, amendment A9) is written before kScriptHeader.
    static std::unique_ptr<RecordingInput> create(xapi::InputSource& inner, const std::filesystem::path& file,
                                                  std::string& err, const std::string& preamble = {});
    ~RecordingInput() override;
    RecordingInput(const RecordingInput&) = delete;
    RecordingInput& operator=(const RecordingInput&) = delete;

    uint32_t connected_mask() override;
    uint32_t port_generation(int port) override { return inner_.port_generation(port); }
    xapi::GamepadState state(int port, uint32_t poll_index) override;
    void rumble(int port, uint16_t left, uint16_t right) override { inner_.rumble(port, left, right); }

private:
    RecordingInput(xapi::InputSource& inner, std::FILE* out) : inner_(inner), out_(out) {}
    void write_line(const ScriptLine& line);

    struct PortRecord {
        bool polled = false;         // its first poll has been written
        bool disconnected = false;   // its disconnect has been written
        xapi::GamepadState last;
        uint32_t next_poll = 0;      // the poll index after the last one served
    };
    xapi::InputSource& inner_;
    std::FILE* out_;
    std::array<PortRecord, kPorts> ports_{};
};

}  // namespace host::input
