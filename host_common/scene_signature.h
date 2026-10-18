#pragma once
// The scene signature (spec M18-D0 "Scene signature", D10): a device run's landing in a measurement window is not
// guaranteed (its loading ticks differ from the PC's, and free roam is steered by the stick), so every timing run logs,
// per window, numbers and a path that a reference run on the hybrid host must match: the window's mean draws a frame
// and its mean MiB of vertex and index runs a frame, from xd3d8's totals (xd3d8::published_draw_totals), and the Xbox
// path of the last file the game opened before the window (xkrnl::last_opened_file). No probe is taken, and nothing
// the game can see is read or changed beyond two counters, so deterministic runs stay byte-identical.
//
// When each window closes (the windows of measure_windows.h, by frame or by tick):
//   scene <w>: draws <x> a frame, runs <y> MiB a frame, file <path>
// "a frame" divides by the game's own Swaps in the window (DrawTotals::frames), which drops in the frame queue do not
// change. Under --d3d-discard nothing is recorded, so the runs read "runs discarded"; before any open the path reads
// "(none)". A window the run never closed logs "scene <w>: not reached" at exit.
#include <xd3d8/xd3d8.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "measure_windows.h"

namespace host {

struct SceneSample {
    xd3d8::DrawTotals totals;
    std::string file;   // the last file opened, at the window's first frame
};

std::string scene_window_line(const std::string& label, const SceneSample& first, const SceneSample& last);

class SceneWindows {
public:
    explicit SceneWindows(std::vector<MeasureWindow> windows);
    bool empty() const { return tracker_.empty(); }
    // One presented frame; `sample` is called only when a window opens or closes on it. Returns the closed windows'
    // lines.
    std::vector<std::string> on_frame(uint64_t frame, std::optional<uint32_t> tick,
                                      const std::function<SceneSample()>& sample);
    std::vector<std::string> unfinished_lines() const;

private:
    WindowTracker tracker_;
    std::vector<SceneSample> first_;
    std::vector<size_t> opened_, closed_;
};

}  // namespace host
