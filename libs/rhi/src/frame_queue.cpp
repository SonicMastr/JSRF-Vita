#include <xplat/xplat.h>

#include <cstdio>
#include <cstdlib>
#include <utility>

#include "rhi/rhi.h"

namespace rhi {

FrameQueue::FrameQueue(size_t capacity)
    : capacity_(capacity == 0 ? 1 : capacity), lock_(xplat_mutex_create()), arrived_(xplat_cond_create()) {
    // Nothing can hand frames over without them; stop loudly, like xkrnl's ExitSignal does.
    if (!lock_ || !arrived_) {
        std::fprintf(stderr, "rhi: cannot create the frame queue's mutex or condition variable\n");
        std::abort();
    }
}

FrameQueue::~FrameQueue() {
    xplat_cond_destroy(arrived_);
    xplat_mutex_destroy(lock_);
}

size_t FrameQueue::push(FrameList&& frame) {
    xplat_mutex_lock(lock_);
    size_t dropped_now = 0;
    if (frames_.size() >= capacity_) {
        // The oldest frame is not drawn, but its texture commands must still reach the backend (plan ruling R4): they
        // move to the front of the frame that now runs first, which is the pushed one when the queue holds only one.
        FrameList oldest = std::move(frames_.front());
        frames_.pop_front();
        FrameList& next = frames_.empty() ? frame : frames_.front();
        next.absorb_resources(std::move(oldest));
        ++dropped_;
        dropped_now = 1;
    }
    frames_.push_back(std::move(frame));
    xplat_cond_signal(arrived_);
    xplat_mutex_unlock(lock_);
    return dropped_now;
}

bool FrameQueue::pop_wait(FrameList& out, uint64_t timeout_ns) {
    xplat_mutex_lock(lock_);
    if (frames_.empty() && timeout_ns > 0) {
        // One timed wait, then re-check: a spurious wake-up only shortens the wait, which the render loop tolerates
        // (it calls pop_wait again).
        xplat_cond_wait_timeout_ns(arrived_, lock_, timeout_ns);
    }
    const bool got = !frames_.empty();
    if (got) {
        out = std::move(frames_.front());
        frames_.pop_front();
    }
    xplat_mutex_unlock(lock_);
    return got;
}

uint64_t FrameQueue::dropped() const {
    xplat_mutex_lock(lock_);
    const uint64_t n = dropped_;
    xplat_mutex_unlock(lock_);
    return n;
}

}  // namespace rhi
