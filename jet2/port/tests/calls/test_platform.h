// The engine's platform for the tests: the PC's (calls/platform_std.h), with the log kept instead of printed.
#pragma once

#include <mutex>
#include <string>
#include <vector>

#include "platform_std.h"

namespace test {

class Platform : public jet2::calls::StdPlatform {
public:
    void log(const char* line) override {
        std::lock_guard<std::mutex> lock(mutex_);
        lines_.emplace_back(line);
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
