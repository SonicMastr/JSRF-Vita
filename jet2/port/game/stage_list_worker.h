// The hand-over of one job at a time from the game thread to the thread that runs it (the stage's list job,
// stage_list.h). The worker sleeps between jobs; the game thread looks a short while for a job's end before it sleeps
// (calls/spin.h). Nothing is locked: the job's number is written last (release) and read first (acquire), so whoever
// sees it sees what was written before it.
#pragma once

#include <stdint.h>

#include <atomic>

#include "../calls/spin.h"
#include "../gxm/wake.h"

namespace jet2::stage_list {

// How long the game thread looks again for the job's end before it sleeps.
constexpr uint64_t kWaitSpinUs = 100;

class HandOver {
public:
    HandOver(gxm::WakeSignal & work, gxm::WakeSignal & finished) : work_(work), finished_(finished) {}

    // Game thread, with no job under way (wait()).
    void post(void (*run)(void *), void * argument, uint32_t float_control) {
        run_ = run;
        argument_ = argument;
        float_control_ = float_control;
        posted_.store(posted_.load(std::memory_order_relaxed) + 1, std::memory_order_release);
        work_.post();
    }

    bool finished() const {
        return done_.load(std::memory_order_acquire) == posted_.load(std::memory_order_relaxed);
    }

    // Game thread: until the posted job is done. now_us is the clock of the look before the sleep.
    template <class Clock> void wait(Clock && now_us) {
        if (calls::spin_for(now_us, kWaitSpinUs, [this] { return finished(); })) return;
        while (!finished()) finished_.wait();   // (a post left from a job before only means one more look)
    }

    // The worker's loop, until stop(). set_float_control: the job computes with the poster's rounding modes.
    template <class SetFloatControl> void serve(SetFloatControl && set_float_control) {
        uint32_t done = done_.load(std::memory_order_relaxed);
        for (;;) {
            while (posted_.load(std::memory_order_acquire) == done) {
                if (stop_.load(std::memory_order_acquire)) return;
                work_.wait();
            }
            done = posted_.load(std::memory_order_acquire);
            set_float_control(float_control_);
            run_(argument_);
            done_.store(done, std::memory_order_release);
            finished_.post();
        }
    }

    // Game thread: serve() returns once the job under way is done (the tests; the game's process just ends).
    void stop() {
        stop_.store(true, std::memory_order_release);
        work_.post();
    }

private:
    gxm::WakeSignal & work_;
    gxm::WakeSignal & finished_;
    void (*run_)(void *) = nullptr;
    void * argument_ = nullptr;
    uint32_t float_control_ = 0;
    std::atomic<uint32_t> posted_{0};
    std::atomic<uint32_t> done_{0};
    std::atomic<bool> stop_{false};
};

}  // namespace jet2::stage_list
