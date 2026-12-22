// What a thread of the ring sleeps on: a counting semaphore behind a two-call interface.
//
// On the PC and in the tests it is CvWakeSignal. On the Vita it can be a kernel semaphore (SDK reference, System
// Internals Guide: kernel prototypes and SCE_KERNEL_ERROR_SEMA_OVF):
//     create: sceKernelCreateSema(name, 0 /*attr*/, 0 /*initCount*/, 1 /*maxCount*/, nullptr)
//     post:   sceKernelSignalSema(id, 1)
//     wait:   sceKernelWaitSema(id, 1, nullptr /*no timeout*/)
// A post that finds the count at maxCount fails with SCE_KERNEL_ERROR_SEMA_OVF: ignore it, the waiter will wake anyway.
// The ring allows that: every wait is in a loop that looks at the positions again, so a post too many or too few in
// the count is harmless.
#pragma once

#include <condition_variable>
#include <mutex>

namespace jet2::gxm {

class WakeSignal {
public:
    virtual ~WakeSignal() = default;
    virtual void post() = 0;  // adds one to the count; any thread
    virtual void wait() = 0;  // takes one from the count, sleeping while it is zero
};

class CvWakeSignal : public WakeSignal {
public:
    void post() override {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            count_++;
        }
        changed_.notify_one();
    }
    void wait() override {
        std::unique_lock<std::mutex> lock(mutex_);
        changed_.wait(lock, [this] { return count_ > 0; });
        count_--;
    }

private:
    std::mutex mutex_;
    std::condition_variable changed_;
    unsigned count_ = 0;
};

}  // namespace jet2::gxm
