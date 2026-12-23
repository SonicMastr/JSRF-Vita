// The engine's platform on a PC, for the tests.
#pragma once

#include <thread>

#include "platform.h"

namespace jet2::calls {

class StdPlatform : public Platform {
public:
    std::unique_ptr<gxm::WakeSignal> make_wake_signal(const char* name) override;
    bool start_thread(void (*entry)(void*), void* argument) override;
    void join_thread() override;
    StackBounds current_stack() override;
    bool fourth_core() override { return true; }
    uint32_t float_control() override { return 0; }
    void set_float_control(uint32_t) override {}
    uint64_t now_us() override;
    void log(const char* line) override;   // to stderr

private:
    std::thread thread_;
};

}  // namespace jet2::calls
