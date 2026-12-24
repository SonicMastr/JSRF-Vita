// The device thread of thread mode and the ring it plays (spec M30-D3, D7). The game thread writes records and waits
// for them; the device thread plays them in order (replay.cpp) and touches nothing but the ring while it has none.
#pragma once

#include <stdint.h>

#include <atomic>
#include <memory>

#include "../gxm/ring.h"
#include "platform.h"
#include "records.h"

namespace jet2::calls {

class DeviceThread {
public:
    // The game thread shows the device thread its records this many at a time, and wakes it then if it sleeps; a frame's
    // end and a wait show the rest (spec M30-D17). Each time costs the game thread three barriers, which wait for its
    // writes to reach memory, and the game thread is the one with no time to spare.
    static constexpr uint32_t kGroup = 16;

    // Makes a ring of ring_bytes (a power of two, at least 64) and starts the thread, which takes the calling
    // thread's float control word. False when the system gives no memory, signal or thread.
    bool start(Platform& platform, uint32_t ring_bytes);
    // Lets the thread play what is left, ends it and frees the ring. Nothing when it is not running.
    void stop();

    // Game thread, while running: the ring, for the engine's inline record write (recording.h). Null when not running.
    gxm::Ring* ring() const { return ring_.get(); }
    // Game thread. Writes a record: its fixed part, then the tail. Answers its bytes, or 0, and writes nothing, when it
    // would be larger than the ring takes. The device thread sees it with its group.
    uint32_t write(RecordType type, const void* record, uint32_t record_bytes, const void* tail, uint64_t tail_bytes);
    // Game thread. As write(), for a tail the caller fills in place before commit(): answers where the tail starts, or
    // null, with nothing written, when the record would be larger than the ring takes (spec M30-D13).
    uint8_t* reserve(RecordType type, const void* record, uint32_t record_bytes, uint64_t tail_bytes);
    void commit();
    // Game thread. Returns once every record written has been played; after that the device thread sleeps or looks
    // at the empty ring until the next one. True when it had to wait.
    bool wait_until_played();
    // Game thread, while running: whether everything written has been played.
    bool played() const { return ring_->drained(); }
    // Game thread, after the last record of a frame: wakes the device thread and returns once the frame before this one
    // has been played to its end (gxm/ring.h, spec M30-D20).
    void end_frame() { ring_->end_frame(); }

    // The game thread's waits, for a full ring and in end_frame(), and the device thread's busy microseconds (which
    // wrap) since start() or reset_counts(); they stay after stop().
    uint64_t full_waits() const { return ring_ ? ring_->stats().full_waits : full_waits_at_stop_; }
    uint64_t frame_waits() const { return ring_ ? ring_->stats().frame_waits : frame_waits_at_stop_; }
    uint64_t frame_wait_us() const { return ring_ ? ring_->stats().frame_wait_ns / 1000 : frame_wait_us_at_stop_; }
    uint32_t busy_us() const { return busy_us_.load(std::memory_order_relaxed); }
    void reset_counts();

private:
    static void entry(void* self);
    void run();

    struct FreeMemory {
        void operator()(void* memory) const;
    };
    Platform* platform_ = nullptr;
    std::unique_ptr<void, FreeMemory> memory_;
    std::unique_ptr<gxm::WakeSignal> consumer_wake_, producer_wake_;
    std::unique_ptr<gxm::Ring> ring_;   // null when not running
    std::atomic<bool> stop_{false};
    uint32_t float_control_ = 0;
    uint64_t full_waits_at_stop_ = 0, frame_waits_at_stop_ = 0, frame_wait_us_at_stop_ = 0;
    // written by the device thread, on a cache line of its own
    alignas(64) std::atomic<uint32_t> busy_us_{0};
};

}  // namespace jet2::calls
