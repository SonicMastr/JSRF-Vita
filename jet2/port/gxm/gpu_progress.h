// The GPU's progress, handed from the render thread (the consumer) back to the device layer's thread (the producer,
// gpu_gxm.h): the number of the newest frame the GPU has finished. The producer needs it before it writes a frame slot
// again and before it frees memory that a released texture or geometry occupies.
//
// Frames are numbered as Recorder and Player number them: from 0, one a Present. The counter is one atomic word; there
// is no lock and no per-frame queue.
//
// The consumer's duty:
//   - Call complete(frame) once the GPU has finished that frame's work, which it learns from the fragment notification
//     attached to the frame's last scene (sceGxmEndScene's fragmentNotification, sceGxmNotificationWait; SDK
//     reference, Graphics Internals Guide 3.7). Every presented frame must be completed, in order.
//   - Do not wait for more records before doing so: the producer may be asleep in wait_until() for a frame whose
//     records are all written. So, before sleeping on an empty ring while a presented frame is not yet completed, wait
//     for that frame's notification and complete it.
#pragma once

#include <atomic>
#include <cstdint>

#include "wake.h"

namespace jet2::gxm {

// The counter before any frame is done: the frame before frame 0.
constexpr uint32_t kNoFrameCompleted = 0xFFFFFFFFu;

// Whether frame `frame` is done when `completed` is the counter. Frame numbers wrap at 2^32.
inline bool frame_done(uint32_t completed, uint32_t frame) { return static_cast<int32_t>(completed - frame) >= 0; }

class GpuProgress {
public:
    // `wake` is what the producer sleeps on; it may be shared with nothing else that counts its posts.
    explicit GpuProgress(WakeSignal& wake) : wake_(wake) {}

    // The consumer's thread. A report of an older frame than the last is ignored.
    //
    // The sleeping protocol is the ring's (ring.cpp): each side stores its own word and then reads the other's, all
    // sequentially consistent, so no wake-up is lost.
    void complete(uint32_t frame) {
        if (frame_done(completed_.load(std::memory_order_relaxed), frame)) return;
        completed_.store(frame, std::memory_order_seq_cst);
        if (waiting_.load(std::memory_order_seq_cst) && waiting_.exchange(false)) wake_.post();
    }

    // Any thread.
    uint32_t completed() const { return completed_.load(std::memory_order_acquire); }

    // The producer's thread: sleeps until the GPU has finished `frame`.
    void wait_until(uint32_t frame) {
        while (!frame_done(completed_.load(std::memory_order_acquire), frame)) {
            waiting_.store(true, std::memory_order_seq_cst);
            if (frame_done(completed_.load(std::memory_order_seq_cst), frame)) break;
            wake_.wait();
        }
        waiting_.store(false, std::memory_order_relaxed);
    }

private:
    std::atomic<uint32_t> completed_{kNoFrameCompleted};
    std::atomic<bool> waiting_{false};
    WakeSignal& wake_;
};

}  // namespace jet2::gxm
