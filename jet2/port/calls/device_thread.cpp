#include "device_thread.h"

#include <stdlib.h>
#include <string.h>

#include "replay.h"

namespace jet2::calls {
namespace {

// The producer wakes a sleeping device thread once every this many records (spec M30-D3).
constexpr uint32_t kWakeEvery = 4;
// How long a side that has nothing to do looks again before it sleeps in the kernel (spec M30-D7).
constexpr uint64_t kSpinUs = 50;
// The ring's memory starts on a cache line.
constexpr size_t kMemoryAlignment = 64;

// Looks at `done` for about kSpinUs, reading the clock only every 64 looks: a look is cheap, the Vita's clock is not.
// True when `done` held in time.
template <class Done>
bool spin_for(Platform& platform, Done done) {
    const uint64_t until = platform.now_us() + kSpinUs;
    for (;;) {
        for (int i = 0; i < 64; i++)
            if (done()) return true;
        if (platform.now_us() >= until) return false;
    }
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
    ring_.reset();
    memory_.reset();
    consumer_wake_.reset();
    producer_wake_.reset();
}

void DeviceThread::reset_counts() {
    full_waits_at_stop_ = 0;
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
    return static_cast<uint32_t>(bytes);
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
    uint64_t woke_us = platform_->now_us();
    const auto count_busy_time = [&] {
        busy_us_.fetch_add(static_cast<uint32_t>(platform_->now_us() - woke_us), std::memory_order_relaxed);
    };
    for (;;) {
        const gxm::RecordHeader* record = nullptr;
        if (spin_for(*platform_, [&] { return (record = ring_->front()) != nullptr; })) {
            play(*record);
            ring_->pop();
        } else if (stop_.load(std::memory_order_seq_cst)) {
            count_busy_time();
            return;   // stop() waited for the records first
        } else {
            count_busy_time();
            ring_->sleep(&stop_);
            woke_us = platform_->now_us();
        }
    }
}

}  // namespace jet2::calls
