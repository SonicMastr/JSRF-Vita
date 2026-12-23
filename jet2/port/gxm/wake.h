// What a thread of the ring sleeps on: a flag or a count behind a two-call interface.
//
// On the PC and in the tests it is CvWakeSignal, a count. On the Vita it is a kernel event flag of one bit
// (wake_vita.h): posting it twice is no error, and one wait takes both. A semaphore of one count cannot be used:
// signalling it at its maximum is SCE_KERNEL_ERROR_SEMA_OVF, which the system reports on the console every time.
// The ring allows a wake too many or a post taken twice: every wait is in a loop that looks at the positions again.
#pragma once

#include <condition_variable>
#include <mutex>

namespace jet2::gxm {

class WakeSignal {
public:
    virtual ~WakeSignal() = default;
    virtual void post() = 0;  // any thread
    virtual void wait() = 0;  // sleeps until posted, and takes the post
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
