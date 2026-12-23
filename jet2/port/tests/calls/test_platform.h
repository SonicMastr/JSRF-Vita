// The engine's platform for the tests: the PC's (calls/platform_std.h), with the log kept instead of printed, and a
// fourth core and a float control word that a test sets.
#pragma once

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

#include "platform_std.h"

namespace test {

class Platform : public jet2::calls::StdPlatform {
public:
    bool has_fourth_core = true;
    uint32_t game_float_control = 0;                 // what float_control() answers
    std::atomic<uint32_t> device_float_control{0};   // what set_float_control() was last given
    std::atomic<int> float_control_sets{0};
    // With a fake clock, now_us() is fake_time_us, which every reading moves on by one (a look that times out must see
    // time pass). The engine's readings are otherwise a PC's.
    bool fake_clock = false;
    std::atomic<uint64_t> fake_time_us{0};
    std::function<void()> on_log;   // run after a line is kept: what a logger does besides

    uint64_t now_us() override {
        return fake_clock ? fake_time_us.fetch_add(1) + 1 : jet2::calls::StdPlatform::now_us();
    }

    bool fourth_core() override { return has_fourth_core; }
    uint32_t float_control() override { return game_float_control; }
    void set_float_control(uint32_t value) override {
        device_float_control = value;
        float_control_sets++;
    }
    void log(const char* line) override {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            lines_.emplace_back(line);
        }
        if (on_log) on_log();
    }
    std::vector<std::string> lines() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return lines_;
    }

private:
    mutable std::mutex mutex_;
    std::vector<std::string> lines_;
};

}  // namespace test
