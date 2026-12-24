#include "scan_queue.h"

#include <cassert>

#include "create_times.h"
#include "texture_data.h"

namespace jet2::gxm {

uint32_t float_control() {
#if defined(__arm__)
    uint32_t value;
    __asm__ volatile("vmrs %0, fpscr" : "=r"(value));
    return value;
#else
    return 0;
#endif
}

void set_float_control(uint32_t value) {
#if defined(__arm__)
    __asm__ volatile("vmsr fpscr, %0" : : "r"(value));
#else
    (void)value;
#endif
}

ScanQueue::ScanQueue(Staging& staging, WakeSignal& wake, uint64_t limit_bytes)
    : staging_(staging), wake_(wake), limit_bytes_(limit_bytes) {}

ScanQueue::~ScanQueue() {
    for (const std::unique_ptr<ScanJob>& job : pending_)
        if (!job->done.load(std::memory_order_acquire)) staging_.release(job->block);
}

bool ScanQueue::has_room(uint32_t bytes) const {
    const uint32_t waiting = head_.load(std::memory_order_relaxed) - tail_.load(std::memory_order_acquire);
    const uint32_t waiting_bytes = pushed_bytes_ - done_bytes_.load(std::memory_order_acquire);
    return waiting < kSlots && static_cast<uint64_t>(waiting_bytes) + bytes <= limit_bytes_;
}

void ScanQueue::push(std::unique_ptr<ScanJob> job) {
    const uint32_t head = head_.load(std::memory_order_relaxed);
    assert(head - tail_.load(std::memory_order_acquire) < kSlots);
    pushed_bytes_ += job->bytes;
    ring_[head % kSlots] = job.get();
    pending_.push_back(std::move(job));
    head_.store(head + 1, std::memory_order_release);
    wake_.post();
}

std::unique_ptr<ScanJob> ScanQueue::take_done() {
    if (pending_.empty() || !pending_.front()->done.load(std::memory_order_acquire)) return nullptr;
    std::unique_ptr<ScanJob> job = std::move(pending_.front());
    pending_.pop_front();
    return job;
}

void ScanQueue::stop() {
    stopping_.store(true, std::memory_order_release);
    wake_.post();
}

bool ScanQueue::run_one() {
    const uint32_t tail = tail_.load(std::memory_order_relaxed);
    if (tail == head_.load(std::memory_order_acquire)) return false;
    ScanJob& job = *ring_[tail % kSlots];
    const uint64_t began = create_clock_us();
    set_float_control(job.float_control);
    if (job.is_texture) {
        tight_levels(job.desc, job.block, levels_);
        job.texture_scan = scan_texture(job.desc, levels_.data(), job.census);
    } else {
        // the vertices, then the indices (Recorder::create_geometry)
        const auto* block = static_cast<const uint8_t*>(job.block);
        const uint32_t vertex_bytes = job.stride * job.vertex_count;
        job.geometry_scan = scan_geometry(reinterpret_cast<const float*>(block), job.stride, job.vertex_count,
                                          reinterpret_cast<const uint32_t*>(block + vertex_bytes), job.index_count,
                                          job.address_wanted, job.runs);
    }
    staging_.release(job.block);
    job.us = static_cast<uint32_t>(create_clock_us() - began);
    done_bytes_.fetch_add(job.bytes, std::memory_order_release);
    job.done.store(true, std::memory_order_release);   // the last touch: the device thread may free the job now
    tail_.store(tail + 1, std::memory_order_release);
    return true;
}

void ScanQueue::run() {
    while (!stopping_.load(std::memory_order_acquire))
        if (!run_one()) wake_.wait();
}

}  // namespace jet2::gxm
