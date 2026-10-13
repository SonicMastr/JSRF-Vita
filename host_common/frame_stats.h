#pragma once
// The pacing line "frame <n>: <fps> fps, game QPC drift <x>%" (spec M3a §5.4, criterion 3; plan ruling P5), every
// 600 presented frames by default (10 s at 59.94 Hz); Vita uses a shorter window (M15 criterion 5).
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>

namespace host {

class FrameStats {
public:
    static constexpr uint64_t kFramesPerLine = 600;
    // The hybrid host calls the game's QueryPerformanceCounter entry (0x00145560).
    // The native host supplies its runtime clock scaled to Xbox ticks instead
    // (host_native/boot.cpp game_ticks), so its drift is a shared-clock consistency
    // check, not an independent observation of the game's QPC calls or pacing.
    // Sample both providers at the first frame and at every line.
    explicit FrameStats(std::function<uint64_t()> game_ticks, uint64_t frames_per_line = kFramesPerLine)
        : game_ticks_(std::move(game_ticks)), frames_per_line_(frames_per_line ? frames_per_line : kFramesPerLine) {}

    // Called once per presented frame with the total count and the host time. Returns the line to log when
    // frames_per_line frames have passed since the last line (or since the first call).
    std::optional<std::string> on_frame(uint64_t frames, uint64_t host_ns);

private:
    std::function<uint64_t()> game_ticks_;
    uint64_t frames_per_line_;
    bool started_ = false;
    uint64_t last_frames_ = 0;
    uint64_t last_ns_ = 0;
    uint64_t last_game_ticks_ = 0;
};

}  // namespace host
