// A single-producer, single-consumer ring of variable-length records: the hand-off from one thread to another. The call
// engine's goes from the game thread to the device thread (calls/), the renderer's from the device layer's thread
// (gpu_gxm.h) to the render thread, which calls libgxm. Their cores are the placement table's
// (platform/src/placement.cpp). Design: renderer-design.md section 5.
//
// - A record is never split: what does not fit before the end of the memory is skipped with a padding record.
// - Each side publishes its position in groups, so that the other core's copy of it is taken away once a group and not
//   once a record (spec M30-D17). No locks, and after construction no allocation.
// - The producer publishes with a release store every publish_every records, and at publish() and wake(). So a record
//   is seen at the latest once publish_every - 1 more are committed, or at once after publish() or wake(); a producer
//   that stops for long must call wake(). publish_every 1 publishes every record.
// - The consumer publishes what it popped (a padding record counts as one) every kPublishPops records, as soon as it
//   has popped all it has seen (so before front() finds nothing and before it can sleep), and as soon as it reaches the
//   position a sleeping producer waits for.
// - The consumer sleeps on a WakeSignal. The producer signals it once every wake_every records, at a frame's end and
//   before the producer itself waits; not for every record, and not at publish(). So a sleeping consumer may leave the
//   last few records unplayed until then.
// - A full ring makes the producer wait; so does ending a frame while the consumer is still on the frame before.
// Positions count bytes since the start and wrap at 2^32; only their differences are used.
//
// A stage (add_stage; M33a) is a third thread between the two: a record the producer publishes is first the stage's, which
// reads it and may change it in place, and the consumer sees it once the stage has passed it (staged_). The producer's
// wake() wakes the stage instead of the consumer. The stage publishes what it passed every publish_every records and
// whenever it has passed all it saw, wakes the consumer every wake_every records, and flushes (publishes and wakes)
// before it sleeps, so that (a) to (c) below still hold: a sleeping producer's records reach the consumer.
//
// Why neither side sleeps for ever, and drained() is never early (spec M30-D17). The sleeping protocol itself is
// described in ring.cpp.
// (a) A producer sleeps for a position no later than what the wake() before its sleep published. The consumer gets
//     there, since it has records until then and so does not sleep, and it publishes once it has popped all it has seen,
//     if not before. The sleeping protocol then wakes the producer.
// (b) A consumer sleeps only when it has popped all it found published, and only wake() wakes it (publish() does not).
//     A record committed after that is followed by a wake() within wake_every records, at a frame's end or before the
//     producer waits; wake() publishes everything and, by the sleeping protocol, the consumer sees it or is posted.
// (c) drained() is "the published tail equals the producer's own position", which counts every committed record,
//     published or not. The tail never passes a record that was not popped, and only a published record can be popped.
#pragma once

#include <atomic>
#include <cassert>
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
    static constexpr uint32_t kDefaultPublishEvery = 8;   // records the producer publishes at a time
    static constexpr uint32_t kPublishPops = 16;          // records the consumer publishes at a time

    // memory: capacity bytes, 4-byte aligned, which outlive the ring. capacity: a power of two from 64 to 2^30.
    Ring(void* memory, uint32_t capacity, WakeSignal& consumer_wake, WakeSignal& producer_wake,
         uint32_t wake_every = kDefaultWakeEvery, uint32_t publish_every = kDefaultPublishEvery);
    Ring(const Ring&) = delete;
    Ring& operator=(const Ring&) = delete;

    // Half the capacity, so that a record and the padding before it always fit; a header can say 65532 at most.
    uint32_t max_record_bytes() const {
        const uint32_t half = capacity_ / 2;
        return half < 65532u ? half : 65532u;
    }

    // ---- the producer's thread ----

    // reserve(), commit() and publish() are defined here, so that where a record is written their common case is a few
    // loads and stores and not three calls: the call engine writes thousands of records a frame (CPU capture
    // m30i-cpu2). What a record seldom needs is in ring.cpp. always_inline: clang 18 (the port's compiler, -O2) left
    // reserve() out of line without it, with its asserts counted.

    // Room for a record of `bytes` (a multiple of 4, at most max_record_bytes()), 4-byte aligned; waits until the
    // consumer has freed it. The caller writes the whole record, header included, then commit()s it.
    __attribute__((always_inline)) void* reserve(uint32_t bytes) {
        assert(bytes % 4 == 0 && bytes >= sizeof(RecordHeader) && bytes <= max_record_bytes());
        assert(reserved_ == 0);
        const uint32_t offset = head_local_ & mask_;
        // The common case: the record fits before the end of the memory, so no padding record goes first, and the room
        // last seen takes it.
        if (bytes > capacity_ - offset || capacity_ - (head_local_ - tail_seen_) < bytes) return reserve_slow(bytes);
        reserved_ = bytes;
        return memory_ + offset;
    }
    // The consumer sees the record when its group is published (above).
    __attribute__((always_inline)) void commit() {
        head_local_ += reserved_;
        reserved_ = 0;
        since_publish_++;
        if (++since_wake_ >= wake_every_) wake();   // publishes too
        else if (since_publish_ >= publish_every_) publish();
    }
    // The consumer sees every committed record now; does not wake it.
    void publish() {
        since_publish_ = 0;
        head_.store(head_local_, std::memory_order_release);
    }
    void wake();       // publishes, and wakes the consumer (with a stage, the stage) if it sleeps
    void end_frame();  // after the frame's last record: wake, then wait until the consumer finished the frame before
    void drain();      // waits until the consumer has popped every record
    bool drained() const;   // true when it has, so drain() would not wait (spec M30-D7)
    void wake_consumer() { consumer_wake_.post(); }   // any thread: after setting the flag sleep() looks at
    const RingStats& stats() const { return stats_; }

    // ---- the consumer's thread ----

    const RecordHeader* front();  // the oldest record not popped, or null
    void pop();                   // done with front()'s record: its bytes may be written again
    void sleep(const std::atomic<bool>* stop = nullptr);   // until there is a record or `stop` is set

    // ---- the stage's thread ----

    // Before any thread uses the ring. `stage_wake`: what the stage sleeps on.
    void add_stage(WakeSignal& stage_wake) {
        stage_wake_ = &stage_wake;
        consumer_head_ = &staged_;
    }
    RecordHeader* stage_front();   // the oldest record not passed, or null
    void stage_pass();             // done with stage_front()'s record: the consumer may have it
    void stage_flush();            // the consumer has every record passed, and is woken if it sleeps
    void stage_sleep(const std::atomic<bool>* stop = nullptr);   // flushes, then sleeps until a record or `stop`
    void remove_stage() {          // add_stage undone, before any other thread uses the ring
        stage_wake_ = nullptr;
        consumer_head_ = &head_;
    }
    void wake_stage() { stage_wake_->post(); }   // any thread: after setting the flag stage_sleep() looks at

private:
    // reserve() for a record that needs a padding record before it, a new look at the consumer's position, or a wait.
    __attribute__((noinline, cold)) void* reserve_slow(uint32_t bytes);
    void wait_for_tail(uint32_t target, uint64_t& waits, uint64_t& wait_ns);
    void advance(uint32_t bytes);             // the consumer is done with `bytes` at read_: a record, or padding
    bool producer_waits_for_read() const;     // a hint for advance()
    void publish_popped();                    // tail_ = read_, and the producer is woken if that is its position
    void wake_if_asleep(std::atomic<bool>& asleep, WakeSignal& signal);

    uint8_t* const memory_;
    const uint32_t capacity_, mask_, wake_every_, publish_every_;
    WakeSignal& consumer_wake_;
    WakeSignal& producer_wake_;
    WakeSignal* stage_wake_ = nullptr;   // add_stage
    const std::atomic<uint32_t>* consumer_head_ = &head_;   // the end of what the consumer may pop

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
    uint32_t since_publish_ = 0;           // records committed since the last publish
    uint32_t frame_end_ = 0;               // head_ at the last end_frame()
    RingStats stats_;

    alignas(64) std::atomic<uint32_t> staged_{0};   // written by the stage: the end of what it passed
    alignas(64) std::atomic<bool> stage_asleep_{false};

    alignas(64) uint32_t stage_read_ = 0;   // the stage's own
    uint32_t stage_head_seen_ = 0;          // head_ as the stage last read it
    uint32_t stage_since_publish_ = 0, stage_since_wake_ = 0;   // records passed since each

    alignas(64) uint32_t read_ = 0;  // the consumer's own
    uint32_t head_seen_ = 0;         // head_ as the consumer last read it
    uint32_t unpublished_pops_ = 0;  // records and padding popped and not yet in tail_
};

}  // namespace jet2::gxm
