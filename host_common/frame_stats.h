#pragma once
// The pacing line "frame <n>: <fps> fps, game QPC drift <x>%" (spec M3a §5.4, criterion 3; plan ruling P5), every
// 600 presented frames by default (10 s at 59.94 Hz); Vita uses a shorter window (M15 criterion 5). With the draw-tick
// hook installed (logic catch-up, spec M16-D12) it ends ", game <T> ticks/s": the game's mode-0 ticks per real second
// over the same window, which differs from the shown rate once ticks run without a shown frame. The prefix never
// changes (device scripts parse "frame (\d+): ([\d.]+) fps"); without the hook the suffix is omitted. With a game-tick
// reader (spec M18-D10) the line then ends ", tick <k>": the game's own tick counter game+0x87E0 when the line is
// written, so a window can be chosen by scene time when catch-up decouples frames from ticks (M18-D0); it is left out
// while the game object does not exist yet.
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

    // The count of game ticks so far (the draw-tick hook's draw_tick_count); read from the render thread. Set before the
    // first on_frame; without it the line has no ticks/s suffix.
    void set_tick_counter(std::function<uint64_t()> game_tick_count) { tick_count_ = std::move(game_tick_count); }
    // The game's tick counter (pacing/game_tick.h read_game_tick), for the ", tick <k>" field; nullopt leaves it out.
    void set_game_tick(std::function<std::optional<uint32_t>()> game_tick) { game_tick_ = std::move(game_tick); }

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
    std::function<uint64_t()> tick_count_;
    uint64_t last_tick_count_ = 0;
    std::function<std::optional<uint32_t>()> game_tick_;
};

}  // namespace host
