#pragma once
// A lock for a table touched by one thread in practice (the game thread registers objects and models and posts), so that no
// system call is paid: the Vita's std::mutex is a kernel lightweight mutex, and the pose entries are called some hundred times a
// frame (spec M19-D8: p72's profile showed the draw's and the game thread's kernel rows 0.6 ms a frame higher with the copies on).
// Holders keep it for a few instructions, never across a call into guest code.
#include <atomic>

namespace native {

class SpinLock {
public:
    void lock() {
        while (flag_.test_and_set(std::memory_order_acquire)) {
        }
    }
    void unlock() { flag_.clear(std::memory_order_release); }

private:
    std::atomic_flag flag_ = ATOMIC_FLAG_INIT;
};

}  // namespace native
