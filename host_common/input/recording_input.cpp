#include "input/recording_input.h"

namespace host::input {

std::unique_ptr<RecordingInput> RecordingInput::create(xapi::InputSource& inner, const std::filesystem::path& file,
                                                       std::string& err, const std::string& preamble) {
    std::FILE* out = nullptr;
    // _wfopen_s: the host is Windows-only, and the path may hold characters outside the ANSI code page.
    if (_wfopen_s(&out, file.c_str(), L"wb") != 0 || !out) {
        err = "cannot create the recording " + file.string();
        return nullptr;
    }
    std::unique_ptr<RecordingInput> recorder(new RecordingInput(inner, out));
    if (!preamble.empty()) std::fputs(preamble.c_str(), out);
    std::fputs((std::string(kScriptHeader) + "\n").c_str(), out);
    std::fflush(out);
    return recorder;
}

RecordingInput::~RecordingInput() {
    std::fclose(out_);
}

// Every line is flushed at once: jsrf.exe ends with ExitProcess (host/runtime/guest_exit.cpp), which runs no
// destructor, so buffered lines would be lost. Analog sticks can change on many polls, but flushing one short line at
// a time is still cheap next to a 16 ms game tick.
void RecordingInput::write_line(const ScriptLine& line) {
    std::fputs((format_line(line) + "\n").c_str(), out_);
    std::fflush(out_);
}

uint32_t RecordingInput::connected_mask() {
    const uint32_t mask = inner_.connected_mask();
    for (int port = 0; port < kPorts; ++port) {
        PortRecord& record = ports_[size_t(port)];
        if (!record.polled || record.disconnected || (mask & (1u << port)) != 0) continue;
        ScriptLine line;
        line.poll = record.next_poll;
        line.port = port;
        line.disconnect = true;
        write_line(line);
        record.disconnected = true;
    }
    return mask;
}

xapi::GamepadState RecordingInput::state(int port, uint32_t poll_index) {
    const xapi::GamepadState state = inner_.state(port, poll_index);
    if (port < 0 || port >= kPorts) return state;
    PortRecord& record = ports_[size_t(port)];
    if (record.disconnected) return state;
    if (!record.polled || state != record.last) {
        ScriptLine line;
        line.poll = poll_index;
        line.port = port;
        line.state = state;
        write_line(line);
    }
    record.polled = true;
    record.last = state;
    record.next_poll = poll_index + 1;
    return state;
}

}  // namespace host::input
