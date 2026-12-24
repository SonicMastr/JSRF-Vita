#include "device_thread.h"

#include <stdlib.h>
#include <string.h>

#include "../profile/ab_switch.h"
#include "record_write.h"
#include "replay.h"
#include "spin.h"

namespace jet2::calls {
namespace {

// How long a side that has nothing to do looks again before it sleeps in the kernel (spec M30-D7).
constexpr uint64_t kSpinUs = 50;
// The ring's memory starts on a cache line.
constexpr size_t kMemoryAlignment = 64;

// The records are written by the game thread's core up to a frame before they are played, into a ring too large to
// stay in the first-level cache, so each new line of them is a miss the replay waits for (the first instruction after
// a record's first load is the hottest of several setters in CPU capture m31r-street). Asking for the lines some
// records ahead moves that wait off the replay's path. Only a hint: nothing is read, so a line past what was written,
// or past the ring's memory, does no harm (a preload never faults). Records lie end to end, so asking for as many
// bytes ahead as each record has asks for every line.
constexpr uint32_t kReadAheadBytes = 384;
constexpr uint32_t kCacheLineBytes = 32;   // Cortex-A9
ab::Switch read_ahead("JET2_M33_READAHEAD");

__attribute__((always_inline)) inline void ask_ahead(const gxm::RecordHeader& record) {
    const char* ahead = reinterpret_cast<const char*>(&record) + kReadAheadBytes;
    for (uint32_t at = 0; at < record.size; at += kCacheLineBytes) __builtin_prefetch(ahead + at);
}

// Looks at `done` for about kSpinUs (spin.h). True when `done` held in time.
template <class Done>
bool spin_for(Platform& platform, Done done) {
    return jet2::calls::spin_for([&platform] { return platform.now_us(); }, kSpinUs, done);
}

}  // namespace

void DeviceThread::FreeMemory::operator()(void* memory) const { free(memory); }

bool DeviceThread::start(Platform& platform, uint32_t ring_bytes) {
    platform_ = &platform;
    memory_.reset(aligned_alloc(kMemoryAlignment, ring_bytes));
    consumer_wake_ = platform.make_wake_signal("call ring device");
    producer_wake_ = platform.make_wake_signal("call ring game");
    if (!memory_ || !consumer_wake_ || !producer_wake_) return false;
    ring_ = std::make_unique<gxm::Ring>(memory_.get(), ring_bytes, *consumer_wake_, *producer_wake_, kGroup,
                                        kGroup);
    stop_ = false;
    float_control_ = platform.float_control();
    if (platform.start_thread(&DeviceThread::entry, this)) return true;
    ring_.reset();
    return false;
}

void DeviceThread::stop() {
    if (!ring_) return;
    wait_until_played();
    stop_.store(true, std::memory_order_seq_cst);
    ring_->wake_consumer();
    platform_->join_thread();
    full_waits_at_stop_ = ring_->stats().full_waits;
    frame_waits_at_stop_ = ring_->stats().frame_waits;
    frame_wait_us_at_stop_ = ring_->stats().frame_wait_ns / 1000;
    ring_.reset();
    memory_.reset();
    consumer_wake_.reset();
    producer_wake_.reset();
}

void DeviceThread::reset_counts() {
    full_waits_at_stop_ = frame_waits_at_stop_ = frame_wait_us_at_stop_ = 0;
    busy_us_.store(0, std::memory_order_relaxed);
}

uint32_t DeviceThread::write(RecordType type, const void* record, uint32_t record_bytes, const void* tail,
                             uint64_t tail_bytes) {
    return put_record(*ring_, type, record, record_bytes, tail, tail_bytes);
}

uint8_t* DeviceThread::reserve(RecordType type, const void* record, uint32_t record_bytes, uint64_t tail_bytes) {
    const uint64_t bytes = record_size(record_bytes, tail_bytes);
    if (bytes > ring_->max_record_bytes()) return nullptr;
    uint8_t* at = start_record(*ring_, type, record, record_bytes, static_cast<uint32_t>(bytes));
    return at + record_bytes;
}

void DeviceThread::commit() { ring_->commit(); }

bool DeviceThread::wait_until_played() {
    if (ring_->drained()) return false;
    ring_->wake();
    if (!spin_for(*platform_, [this] { return ring_->drained(); })) ring_->drain();
    return true;
}

void DeviceThread::entry(void* self) { static_cast<DeviceThread*>(self)->run(); }

void DeviceThread::run() {
    // Jet2's vertex math must round the same here as on the game thread.
    platform_->set_float_control(float_control_);
    // Busy is the time it had records to play: from a record's arrival to the first look that finds the ring empty.
    // The clock is read only there, never between two records that were waiting.
    uint64_t busy_from_us = platform_->now_us();
    for (;;) {
        const gxm::RecordHeader* record = ring_->front();
        if (record == nullptr) {
            busy_us_.fetch_add(static_cast<uint32_t>(platform_->now_us() - busy_from_us), std::memory_order_relaxed);
            if (!spin_for(*platform_, [&] { return (record = ring_->front()) != nullptr; })) {
                if (stop_.load(std::memory_order_seq_cst)) return;   // stop() waited for the records first
                ring_->sleep(&stop_);
            }
            busy_from_us = platform_->now_us();
            if (record == nullptr) continue;   // woken: look again
        }
        if (read_ahead.on()) ask_ahead(*record);
        play(*record);
        ring_->pop();
    }
}

}  // namespace jet2::calls
