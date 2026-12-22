// The ring's WakeSignal (wake.h) over a kernel semaphore of at most one count, and the time its waiter has slept.
#pragma once

#include <psp2/types.h>

#include <cstdint>
#include <string>

#include "wake.h"

namespace jet2::gxm {

class SemaWake : public WakeSignal {
public:
    SemaWake() = default;
    ~SemaWake() override;
    SemaWake(const SemaWake&) = delete;
    SemaWake& operator=(const SemaWake&) = delete;

    bool create(const char* name, std::string& err);
    void post() override;
    void wait() override;
    // Microseconds spent asleep in wait(). Read it on the waiting thread only.
    uint64_t waited_us() const { return waited_us_; }

private:
    SceUID sema_ = -1;
    uint64_t waited_us_ = 0;
};

}  // namespace jet2::gxm
