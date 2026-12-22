// The ring's and the GPU progress's WakeSignal (wake.h) over a kernel semaphore of at most one count.
#pragma once

#include <psp2/types.h>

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

private:
    SceUID sema_ = -1;
};

}  // namespace jet2::gxm
