#include "scene_signature.h"

#include <cstdio>

namespace host {

std::string scene_window_line(const std::string& label, const SceneSample& first, const SceneSample& last) {
    const uint64_t frames = last.totals.frames > first.totals.frames ? last.totals.frames - first.totals.frames : 0;
    const double per_frame = frames ? 1.0 / double(frames) : 0.0;
    char numbers[160];
    if (last.totals.discarded) {
        std::snprintf(numbers, sizeof numbers, "draws %.1f a frame, runs discarded",
                      double(last.totals.draws - first.totals.draws) * per_frame);
    } else {
        std::snprintf(numbers, sizeof numbers, "draws %.1f a frame, runs %.2f MiB a frame",
                      double(last.totals.draws - first.totals.draws) * per_frame,
                      double(last.totals.run_bytes - first.totals.run_bytes) / double(1u << 20) * per_frame);
    }
    return "scene " + label + ": " + numbers + ", file " + (first.file.empty() ? std::string("(none)") : first.file);
}

SceneWindows::SceneWindows(std::vector<MeasureWindow> windows)
    : tracker_(std::move(windows)), first_(tracker_.windows().size()) {}

std::vector<std::string> SceneWindows::on_frame(uint64_t frame, std::optional<uint32_t> tick,
                                                const std::function<SceneSample()>& sample) {
    std::vector<std::string> lines;
    if (!tracker_.on_frame(frame, tick, opened_, closed_)) return lines;
    const SceneSample now = sample();
    for (const size_t i : opened_) first_[i] = now;
    for (const size_t i : closed_) lines.push_back(scene_window_line(tracker_.windows()[i].label(), first_[i], now));
    return lines;
}

std::vector<std::string> SceneWindows::unfinished_lines() const {
    std::vector<std::string> lines;
    for (size_t i = 0; i < tracker_.windows().size(); ++i)
        if (tracker_.state(i) != WindowTracker::State::Closed)
            lines.push_back("scene " + tracker_.windows()[i].label() + ": not reached");
    return lines;
}

}  // namespace host
