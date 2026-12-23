#include "device_thread.h"

#include <stdlib.h>
#include <string.h>

#include "replay.h"
#include "spin.h"

namespace jet2::calls {
namespace {

// The producer wakes a sleeping device thread once every this many records (spec M30-D3).
constexpr uint32_t kWakeEvery = 4;
// How long a side that has nothing to do looks again before it sleeps in the kernel (spec M30-D7).
constexpr uint64_t kSpinUs = 50;
// The ring's memory starts on a cache line.
constexpr size_t kMemoryAlignment = 64;

// The records after which the device thread is to see everything written at once, not when its group is published: the
// ones that can draw, and a frame's end (spec M30-D17). A record type that can draw and is added to records.h belongs
// here too.
bool published_at_once(RecordType type) {
    switch (type) {
    case RecordType::kDrawVertices:
    case RecordType::kDrawIndexedVertices:
    case RecordType::kDrawVerticesUP:
    case RecordType::kDrawIndexedVerticesUP:
    case RecordType::kEnd:
    case RecordType::kClear:
    case RecordType::kEndScene:
        return true;
    default:
        return false;
    }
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
    ring_ = std::make_unique<gxm::Ring>(memory_.get(), ring_bytes, *consumer_wake_, *producer_wake_, kWakeEvery);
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
    const uint64_t bytes = (uint64_t(record_bytes) + tail_bytes + 3) & ~uint64_t(3);
    if (bytes > ring_->max_record_bytes()) return 0;
    uint8_t* at = static_cast<uint8_t*>(ring_->reserve(static_cast<uint32_t>(bytes)));
    memcpy(at, record, record_bytes);
    const RecordHeader header{static_cast<uint16_t>(type), static_cast<uint16_t>(bytes)};
    memcpy(at, &header, sizeof header);
    if (tail_bytes != 0) memcpy(at + record_bytes, tail, static_cast<size_t>(tail_bytes));
    ring_->commit();
    // The frame's end: a sleeping device thread is woken for it, since the game part of Present may pace the game for a
    // long time before anything else is written (spec M30-D20). Other records wake it every kWakeEvery.
    if (type == RecordType::kPresentFrame) ring_->wake();
    else if (published_at_once(type)) ring_->publish();   // does not wake a sleeping device thread
    return static_cast<uint32_t>(bytes);
}

uint8_t* DeviceThread::reserve(RecordType type, const void* record, uint32_t record_bytes, uint64_t tail_bytes) {
    const uint64_t bytes = record_size(record_bytes, tail_bytes);
    if (bytes > ring_->max_record_bytes()) return nullptr;
    uint8_t* at = static_cast<uint8_t*>(ring_->reserve(static_cast<uint32_t>(bytes)));
    memcpy(at, record, record_bytes);
    const RecordHeader header{static_cast<uint16_t>(type), static_cast<uint16_t>(bytes)};
    memcpy(at, &header, sizeof header);
    reserved_type_ = type;
    return at + record_bytes;
}

void DeviceThread::commit() {
    ring_->commit();
    if (published_at_once(reserved_type_)) ring_->publish();   // as write() does
}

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
        play(*record);
        ring_->pop();
    }
}

}  // namespace jet2::calls
