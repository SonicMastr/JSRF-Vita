#include "ring.h"

#include <cassert>
#include <chrono>
#include <cstring>

// The sleeping protocol, the same in both directions. The sleeper stores "asleep", then looks at the other side's
// position again; the waker stores the position, then looks at "asleep". All four accesses are sequentially consistent,
// so at least one of the two sees the other: no wake-up is lost. (Fences would do the same, but ThreadSanitizer does
// not follow them.)

namespace jet2::gxm {

namespace {

// Whether position `position` has reached `target`, positions wrapping at 2^32.
bool reached(uint32_t position, uint32_t target) { return static_cast<int32_t>(position - target) >= 0; }

uint64_t now_ns() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                     std::chrono::steady_clock::now().time_since_epoch())
                                     .count());
}

}  // namespace

Ring::Ring(void* memory, uint32_t capacity, WakeSignal& consumer_wake, WakeSignal& producer_wake, uint32_t wake_every)
    : memory_(static_cast<uint8_t*>(memory)),
      capacity_(capacity),
      mask_(capacity - 1),
      wake_every_(wake_every),
      consumer_wake_(consumer_wake),
      producer_wake_(producer_wake) {
    assert(capacity >= 64 && capacity <= (1u << 30) && (capacity & (capacity - 1)) == 0);
    assert(reinterpret_cast<uintptr_t>(memory) % 4 == 0);
    assert(wake_every > 0);
}

uint32_t Ring::max_record_bytes() const {
    const uint32_t half = capacity_ / 2;
    return half < 65532u ? half : 65532u;
}

void* Ring::reserve(uint32_t bytes) {
    assert(bytes % 4 == 0 && bytes >= sizeof(RecordHeader) && bytes <= max_record_bytes());
    assert(reserved_ == 0);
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

void Ring::commit() {
    head_local_ += reserved_;
    reserved_ = 0;
    head_.store(head_local_, std::memory_order_release);
    if (++since_wake_ >= wake_every_) wake();
}

void Ring::wake() {
    since_wake_ = 0;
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
        if (header->type != kPaddingType) return header;
        advance(header->size);
    }
}

void Ring::pop() {
    const auto* header = reinterpret_cast<const RecordHeader*>(memory_ + (read_ & mask_));
    advance(header->size);
}

void Ring::advance(uint32_t bytes) {
    read_ += bytes;
    tail_.store(read_, std::memory_order_seq_cst);
    if (producer_asleep_.load(std::memory_order_seq_cst) && reached(read_, wake_at_.load(std::memory_order_relaxed)) &&
        producer_asleep_.exchange(false))
        producer_wake_.post();
}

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
