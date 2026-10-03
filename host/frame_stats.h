#pragma once
// The pacing line "frame <n>: <fps> fps, game QPC drift <x>%" (spec M3a §5.4, criterion 3; plan ruling P5), every
// 600 presented frames (10 s at 59.94 Hz).
#include <cstdint>
#include <optional>
#include <string>

namespace host {

class FrameStats {
public:
    static constexpr uint64_t kFramesPerLine = 600;
    // Called once per presented frame with the total count and the host time. Returns the line to log when
    // kFramesPerLine frames have passed since the last line (or since the first call).
    std::optional<std::string> on_frame(uint64_t frames, uint64_t host_ns);

private:
    bool started_ = false;
    uint64_t last_frames_ = 0;
    uint64_t last_ns_ = 0;
};

}  // namespace host
