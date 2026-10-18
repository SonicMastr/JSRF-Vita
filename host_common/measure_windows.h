#pragma once
// Measurement windows (spec M18-D0 "Windows", D1): the ranges of a run that the thread census (--thread-census) and the
// scene signature (--scene-windows) report on. A window is a range of presented frames, counted as the render loop
// counts them for its "frame <n>: <fps> fps" lines, or a range of game ticks (game+0x87E0, the pacing line's
// ", tick <k>"), which M18-D0 uses when catch-up decouples frames from scene time.
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace host {

struct MeasureWindow {
    bool by_tick = false;   // false: frames; true: game ticks
    uint64_t first = 0;     // inclusive bounds, first <= last
    uint64_t last = 0;
    // "121-1111" for frames, "t3600-4400" for ticks: the text the option was given and every line prints.
    std::string label() const;
    bool operator==(const MeasureWindow& other) const {
        return by_tick == other.by_tick && first == other.first && last == other.last;
    }
};

// "121-1111,t3600-4400" -> two windows: comma-separated items, each <first>-<last> (frames, from 1) or t<first>-<last>
// (ticks, from 0), with first <= last, decimal digits only, at most 64 items. False (and `windows` emptied) otherwise.
bool parse_measure_windows(const std::string& text, std::vector<MeasureWindow>& windows);

// Follows the run's presented frames and opens and closes each window once:
//   - a window opens at the first presented frame whose frame number (or tick) is at or past its `first`;
//   - it closes at the first LATER presented frame whose frame number (or tick) is at or past its `last`.
// So a window always spans at least one frame, and a tick window still opens and closes when catch-up presents one
// frame in several ticks (its bounds then fall between two frames). A tick window waits while the tick is unknown
// (the game object does not exist yet).
class WindowTracker {
public:
    explicit WindowTracker(std::vector<MeasureWindow> windows);

    enum class State { Waiting, Open, Closed };
    // One presented frame. Fills `opened` and `closed` with the indices of the windows that open or close on it (a
    // window never does both on one frame), in window order; returns whether either is non-empty.
    bool on_frame(uint64_t frame, std::optional<uint32_t> tick, std::vector<size_t>& opened, std::vector<size_t>& closed);

    const std::vector<MeasureWindow>& windows() const { return windows_; }
    State state(size_t window) const { return states_[window]; }
    bool empty() const { return windows_.empty(); }

private:
    std::vector<MeasureWindow> windows_;
    std::vector<State> states_;
};

}  // namespace host
