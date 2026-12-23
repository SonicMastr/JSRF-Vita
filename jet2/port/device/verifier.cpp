#include "verifier.h"

#include <chrono>
#include <thread>

#include "fast_hash.h"

namespace jet2::device {

bool Verifier::submit(Job job) {
    job.release = releases_.load(std::memory_order_seq_cst);
    return jobs_.push(job);
}

Verifier::Result Verifier::check(const Range & range, uint32_t release) {
    const uint8_t * data = static_cast<const uint8_t *>(range.data);
    Hasher hasher;
    size_t done = 0;
    for (;;) {
        reading_.store(1, std::memory_order_seq_cst);
        if (releases_.load(std::memory_order_seq_cst) != release) {
            reading_.store(0, std::memory_order_release);
            return Result::Released;
        }
        const bool last = range.bytes - done <= PIECE;
        uint64_t hash = 0;
        if (last)
            hash = hasher.finish(data + done, range.bytes - done);
        else
            hasher.blocks(data + done, PIECE);
        reading_.store(0, std::memory_order_release);
        if (last) {
            bytes_.fetch_add(uint32_t(range.bytes), std::memory_order_relaxed);
            return hash == range.expected ? Result::Same : Result::Differs;
        }
        done += PIECE;
    }
}

void Verifier::run() {
    Job job;
    while (jobs_.pop(job)) {
        Result result = Result::Same;
        for (const Range & range : job.ranges) {
            if (!range.data) continue;
            result = check(range, job.release);
            if (result != Result::Same) break;
        }
        if (result == Result::Released)
            released_.fetch_add(1, std::memory_order_relaxed);
        else if (result == Result::Differs && !reports_.push({ job.kind, job.key, job.base, job.generation }))
            dropped_.fetch_add(1, std::memory_order_relaxed);
    }
}

VerifierCounts Verifier::take_counts() {
    VerifierCounts counts;
    counts.bytes = bytes_.exchange(0, std::memory_order_relaxed);
    counts.released = released_.exchange(0, std::memory_order_relaxed);
    counts.dropped = dropped_.exchange(0, std::memory_order_relaxed);
    return counts;
}

void Verifier::releasing(size_t bytes) {
    if (bytes < UNMAPPABLE) return;
    releases_.fetch_add(1, std::memory_order_seq_cst);
    // sleeping, not spinning: the worker's priority is the lowest, and the caller may be on its core
    while (reading_.load(std::memory_order_seq_cst)) std::this_thread::sleep_for(std::chrono::microseconds(30));
}

}  // namespace jet2::device
