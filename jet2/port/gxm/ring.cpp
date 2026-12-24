#include "ring.h"

#include <cassert>
#include <chrono>
#include <cstring>

#include "../profile/ab_switch.h"

// The sleeping protocol, the same in both directions. The sleeper stores "asleep", then looks at the other side's
// position again; the waker stores the position, then looks at "asleep". All four accesses are sequentially consistent,
// so at least one of the two sees the other: no wake-up is lost. (Fences would do the same, but ThreadSanitizer does
// not follow them.)

namespace jet2::gxm {

namespace {

// M41: pop() takes the size front() read of its record, and does not read the header again after the record was used:
// by then the producer may have written the next records into the same line. Off: it reads the header.
jet2::ab::Switch kept_size("JET2_M41_RING");

// Whether position `position` has reached `target`, positions wrapping at 2^32.
bool reached(uint32_t position, uint32_t target) { return static_cast<int32_t>(position - target) >= 0; }

uint64_t now_ns() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                     std::chrono::steady_clock::now().time_since_epoch())
                                     .count());
}

}  // namespace

Ring::Ring(void* memory, uint32_t capacity, WakeSignal& consumer_wake, WakeSignal& producer_wake, uint32_t wake_every,
           uint32_t publish_every)
    : memory_(static_cast<uint8_t*>(memory)),
      capacity_(capacity),
      mask_(capacity - 1),
      wake_every_(wake_every),
      publish_every_(publish_every),
      consumer_wake_(consumer_wake),
      producer_wake_(producer_wake) {
    assert(capacity >= 64 && capacity <= (1u << 30) && (capacity & (capacity - 1)) == 0);
    assert(reinterpret_cast<uintptr_t>(memory) % 4 == 0);
    assert(wake_every > 0 && publish_every > 0);
}

// The whole of reserve(), for the records its short way in ring.h does not take.
void* Ring::reserve_slow(uint32_t bytes) {
    const uint32_t offset = head_local_ & mask_;
    const uint32_t to_end = capacity_ - offset;
    const uint32_t padding = bytes > to_end ? to_end : 0;
    const uint32_t needed = padding + bytes;
    if (capacity_ - (head_local_ - tail_seen_) < needed) {
        tail_seen_ = tail_.load(std::memory_order_acquire);
        if (capacity_ - (head_local_ - tail_seen_) < needed)
            wait_for_tail(head_local_ + needed - capacity_, stats_.full_waits, stats_.full_wait_ns);
    }
    if (padding != 0) {
        // Published with the record that follows it. padding < bytes, so it fits the header's 16 bits.
        const RecordHeader header{kPaddingType, static_cast<uint16_t>(padding)};
        std::memcpy(memory_ + offset, &header, sizeof header);
        head_local_ += padding;
    }
    reserved_ = bytes;
    return memory_ + (head_local_ & mask_);
}

void Ring::wake() {
    since_wake_ = 0;
    since_publish_ = 0;
    head_.store(head_local_, std::memory_order_seq_cst);
    if (consumer_asleep_.load(std::memory_order_seq_cst) && consumer_asleep_.exchange(false)) consumer_wake_.post();
}

void Ring::wait_for_tail(uint32_t target, uint64_t& waits, uint64_t& wait_ns) {
    wake();  // the consumer must be running to get there
    if (!reached(tail_.load(std::memory_order_acquire), target)) {
        waits++;
        const uint64_t start = now_ns();
        for (;;) {
            wake_at_.store(target, std::memory_order_relaxed);
            producer_asleep_.store(true, std::memory_order_seq_cst);
            if (reached(tail_.load(std::memory_order_seq_cst), target)) break;
            producer_wake_.wait();
        }
        producer_asleep_.store(false, std::memory_order_relaxed);
        wait_ns += now_ns() - start;
    }
    tail_seen_ = tail_.load(std::memory_order_acquire);
}

void Ring::end_frame() {
    wake();
    const uint32_t previous = frame_end_;
    frame_end_ = head_local_;
    if (!reached(tail_.load(std::memory_order_acquire), previous))
        wait_for_tail(previous, stats_.frame_waits, stats_.frame_wait_ns);
}

bool Ring::drained() const {
    // acquire: what the consumer did before its last pop() happens before what the producer does after this
    return tail_.load(std::memory_order_acquire) == head_local_;
}

void Ring::drain() {
    stats_.drains++;
    uint64_t waits = 0;
    wait_for_tail(head_local_, waits, stats_.drain_wait_ns);
}

const RecordHeader* Ring::front() {
    for (;;) {
        if (read_ == head_seen_) {
            head_seen_ = head_.load(std::memory_order_acquire);
            if (read_ == head_seen_) return nullptr;
        }
        const auto* header = reinterpret_cast<const RecordHeader*>(memory_ + (read_ & mask_));
        if (header->type != kPaddingType) {
            front_bytes_ = header->size;
            return header;
        }
        advance(header->size);
    }
}

void Ring::pop() {
    // 0: no front() since the last pop (the tests pop several records after one), so the header says.
    const uint32_t bytes = front_bytes_ != 0 && kept_size.on()
                               ? front_bytes_
                               : reinterpret_cast<const RecordHeader*>(memory_ + (read_ & mask_))->size;
    front_bytes_ = 0;
    advance(bytes);
}

void Ring::advance(uint32_t bytes) {
    read_ += bytes;
    unpublished_pops_++;
    // All that was seen is popped: front() finds nothing next unless more has come. The consumer may also never look
    // again (Player::run stops after the shutdown record, while Recorder::shutdown() drains), so this cannot wait for it.
    const bool popped_all_seen = read_ == head_seen_;
    if (unpublished_pops_ >= kPublishPops || popped_all_seen || producer_waits_for_read()) publish_popped();
}

// Read without ordering: it only says when to publish, and publish_popped() looks again by the sleeping protocol. A
// producer missed here is woken at the next group or when all that was seen is popped. Without this a producer at a
// frame's end would sleep until up to a group of records into the next frame had been popped.
bool Ring::producer_waits_for_read() const {
    return producer_asleep_.load(std::memory_order_relaxed) &&
           reached(read_, wake_at_.load(std::memory_order_relaxed));
}

void Ring::publish_popped() {
    unpublished_pops_ = 0;
    tail_.store(read_, std::memory_order_seq_cst);
    if (producer_asleep_.load(std::memory_order_seq_cst) && reached(read_, wake_at_.load(std::memory_order_relaxed)) &&
        producer_asleep_.exchange(false))
        producer_wake_.post();
}

// Nothing is left to publish here: advance() publishes as soon as all that was seen is popped, and a consumer that has
// not popped all it saw has a record, so it does not sleep.
void Ring::sleep(const std::atomic<bool>* stop) {
    while (read_ == head_.load(std::memory_order_acquire)) {
        if (stop != nullptr && stop->load(std::memory_order_seq_cst)) break;
        consumer_asleep_.store(true, std::memory_order_seq_cst);
        if (read_ != head_.load(std::memory_order_seq_cst)) break;
        consumer_wake_.wait();
    }
    consumer_asleep_.store(false, std::memory_order_relaxed);
}

}  // namespace jet2::gxm
