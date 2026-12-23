// A single-producer, single-consumer ring of variable-length records: the hand-off from the game thread (CPU0) to the
// thread that calls libgxm (CPU1). Design: renderer-design.md section 5.
//
// - A record is never split: what does not fit before the end of the memory is skipped with a padding record.
// - The producer publishes with a release store; no locks, and after construction no allocation.
// - The consumer sleeps on a WakeSignal. The producer signals it once every wake_every records, at a frame's end and
//   before the producer itself waits, not for every record. So a sleeping consumer may leave the last few records
//   unplayed until then: a producer that stops for long must call wake().
// - A full ring makes the producer wait; so does ending a frame while the consumer is still on the frame before.
// Positions count bytes since the start and wrap at 2^32; only their differences are used.
#pragma once

#include <atomic>
#include <cstdint>

#include "wake.h"

namespace jet2::gxm {

// Every record starts with this. Sizes are multiples of 4, so a padding header always fits in what is left at the end.
struct RecordHeader {
    uint16_t type;  // kPaddingType is the ring's own; the rest are the caller's (records.h)
    uint16_t size;  // bytes, this header included
};
static_assert(sizeof(RecordHeader) == 4, "a record header is one word");

constexpr uint16_t kPaddingType = 0;

// What the producer waited for. Producer's thread.
struct RingStats {
    uint64_t full_waits = 0, full_wait_ns = 0;    // the ring had no room
    uint64_t frame_waits = 0, frame_wait_ns = 0;  // the consumer was still on the frame before
    uint64_t drains = 0, drain_wait_ns = 0;
};

class Ring {
public:
    static constexpr uint32_t kDefaultWakeEvery = 32;

    // memory: capacity bytes, 4-byte aligned, which outlive the ring. capacity: a power of two from 64 to 2^30.
    Ring(void* memory, uint32_t capacity, WakeSignal& consumer_wake, WakeSignal& producer_wake,
         uint32_t wake_every = kDefaultWakeEvery);
    Ring(const Ring&) = delete;
    Ring& operator=(const Ring&) = delete;

    // Half the capacity, so that a record and the padding before it always fit; a header can say 65532 at most.
    uint32_t max_record_bytes() const;

    // ---- the producer's thread ----

    // Room for a record of `bytes` (a multiple of 4, at most max_record_bytes()), 4-byte aligned; waits until the
    // consumer has freed it. The caller writes the whole record, header included, then commit()s it.
    void* reserve(uint32_t bytes);
    void commit();
    void wake();       // wakes the consumer now if it sleeps
    void end_frame();  // after the frame's last record: wake, then wait until the consumer finished the frame before
    void drain();      // waits until the consumer has popped every record
    bool drained() const;   // true when it has, so drain() would not wait (spec M30-D7)
    void wake_consumer() { consumer_wake_.post(); }   // any thread: after setting the flag sleep() looks at
    const RingStats& stats() const { return stats_; }

    // ---- the consumer's thread ----

    const RecordHeader* front();  // the oldest record not popped, or null
    void pop();                   // done with front()'s record: its bytes may be written again
    void sleep(const std::atomic<bool>* stop = nullptr);   // until there is a record or `stop` is set

private:
    void wait_for_tail(uint32_t target, uint64_t& waits, uint64_t& wait_ns);
    void advance(uint32_t bytes);

    uint8_t* const memory_;
    const uint32_t capacity_, mask_, wake_every_;
    WakeSignal& consumer_wake_;
    WakeSignal& producer_wake_;

    // Each side's words on their own lines, so that one side's writes do not evict the other's (Cortex-A9: 32 bytes).
    alignas(64) std::atomic<uint32_t> head_{0};  // written by the producer: the end of what is published
    alignas(64) std::atomic<uint32_t> tail_{0};  // written by the consumer: the end of what is popped
    alignas(64) std::atomic<bool> consumer_asleep_{false};
    std::atomic<bool> producer_asleep_{false};
    std::atomic<uint32_t> wake_at_{0};  // the tail the sleeping producer waits for

    alignas(64) uint32_t head_local_ = 0;  // the producer's own
    uint32_t tail_seen_ = 0;               // tail_ as the producer last read it
    uint32_t reserved_ = 0;                // bytes of the record reserved and not committed
    uint32_t since_wake_ = 0;              // records committed since the last wake()
    uint32_t frame_end_ = 0;               // head_ at the last end_frame()
    RingStats stats_;

    alignas(64) uint32_t read_ = 0;  // the consumer's own
    uint32_t head_seen_ = 0;         // head_ as the consumer last read it
};

}  // namespace jet2::gxm
