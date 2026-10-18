#include "measure_windows.h"

#include <cstdlib>

namespace host {
namespace {

constexpr size_t kMaxWindows = 64;

bool whole_number(const std::string& text) {
    return !text.empty() && text.size() <= 18 && text.find_first_not_of("0123456789") == std::string::npos;
}

bool parse_one(std::string item, MeasureWindow& window) {
    window = MeasureWindow{};
    if (!item.empty() && item[0] == 't') {
        window.by_tick = true;
        item.erase(0, 1);
    }
    const size_t dash = item.find('-');
    if (dash == std::string::npos) return false;
    const std::string first = item.substr(0, dash), last = item.substr(dash + 1);
    if (!whole_number(first) || !whole_number(last)) return false;
    window.first = std::strtoull(first.c_str(), nullptr, 10);
    window.last = std::strtoull(last.c_str(), nullptr, 10);
    // Frames count from 1 (the render loop's first presented frame); the game's tick counter starts at 0.
    if (!window.by_tick && window.first < 1) return false;
    return window.first <= window.last;
}

}  // namespace

std::string MeasureWindow::label() const {
    return (by_tick ? "t" : "") + std::to_string(first) + "-" + std::to_string(last);
}

bool parse_measure_windows(const std::string& text, std::vector<MeasureWindow>& windows) {
    windows.clear();
    size_t start = 0;
    for (;;) {
        const size_t comma = text.find(',', start);
        MeasureWindow window;
        if (windows.size() == kMaxWindows ||
            !parse_one(text.substr(start, comma == std::string::npos ? std::string::npos : comma - start), window)) {
            windows.clear();
            return false;
        }
        windows.push_back(window);
        if (comma == std::string::npos) return true;
        start = comma + 1;
    }
}

WindowTracker::WindowTracker(std::vector<MeasureWindow> windows)
    : windows_(std::move(windows)), states_(windows_.size(), State::Waiting) {}

bool WindowTracker::on_frame(uint64_t frame, std::optional<uint32_t> tick, std::vector<size_t>& opened,
                             std::vector<size_t>& closed) {
    opened.clear();
    closed.clear();
    for (size_t i = 0; i < windows_.size(); ++i) {
        const MeasureWindow& w = windows_[i];
        if (states_[i] == State::Closed) continue;
        if (w.by_tick && !tick) continue;   // the game object does not exist yet
        const uint64_t position = w.by_tick ? uint64_t(*tick) : frame;
        if (states_[i] == State::Waiting) {
            if (position >= w.first) {
                states_[i] = State::Open;
                opened.push_back(i);
            }
        } else if (position >= w.last) {   // Open, and this is a later frame than the one it opened on
            states_[i] = State::Closed;
            closed.push_back(i);
        }
    }
    return !opened.empty() || !closed.empty();
}

}  // namespace host
