// The verification off the device layer's thread (tracker.h). At a resource's turn that thread queues its memory and
// the hash it had; a low-priority worker on another core hashes it again and reports the ones that differ. A report is
// only a suspicion: the device layer's thread hashes such a resource itself before anything is demoted (tracker.h), so
// a write racing the worker's read costs one hash and no more.
//
// Memory released while queued. The game's memory is unmapped by two calls only, a free of a block of 1 MiB or more
// (platform arena.cpp) and VirtualFree of 64 KiB or more (platform memory.cpp), and both tell WideBlockFreed first
// (host/crt.cpp's free, stubs/watch.cpp's HostVirtualFree). That is patched to call releasing() here, which voids every
// job queued before it and waits until the worker is not reading. The worker marks itself as reading before it looks
// whether its job is void, and both sides are sequentially consistent: either the worker sees the release and leaves
// the block alone, or releasing() sees it reading and waits for the end of that piece.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <atomic>

namespace jet2::device {

enum class Resource : uint8_t { Texture, Geometry };

struct Range {
    const void * data = nullptr;
    size_t bytes = 0;
    uint64_t expected = 0;   // hash_bytes when queued
};

struct Job {
    Resource kind = Resource::Texture;
    const void * key = nullptr;   // the resource's Verify, by which the device layer finds it again
    uintptr_t base = 0;           // the address its generation is kept by
    uint32_t generation = 0;      // when queued: after an announced write a report is of no interest
    Range ranges[2];              // the second empty when there is only one
    uint32_t release = 0;         // set by submit
};

// One use's look at a kept draw's sampled words (geometry_sample.h), left to the worker: the word of each buffer and
// what it was when the draw was kept. One that differs is reported like a job that differs. The game writes a buffer
// it has drawn from only with notice, or so seldom that seeing it one frame later does not show; read on the device
// thread, the two words were a cache miss each for every kept draw (some 1.1 ms a frame for 1270 of them).
struct Look {
    const void * vertex = nullptr;
    const void * index = nullptr;   // null: a draw without indices
    uint32_t vertex_was = 0, index_was = 0;
    const void * key = nullptr;     // as Job's
    uintptr_t base = 0;
    uint32_t generation = 0;
    uint32_t release = 0;           // set by note
    bool since = false;             // generation is Generations::since's, not of()'s
};

// The looks of a frame and more, from the device thread to the worker: as Ring, but the producer publishes what it has
// written when it chooses (not a store that the worker's core reads at every draw), and keeps the two ends on lines of
// their own.
template <uint32_t N>
class LookRing {
public:
    // The producer. False when there is no room.
    bool push(const Look & look) {
        const uint32_t next = (written_ + 1) & (N - 1);
        if (next == seen_tail_) {
            seen_tail_ = tail_.load(std::memory_order_acquire);
            if (next == seen_tail_) return false;
        }
        items_[written_] = look;
        written_ = next;
        return true;
    }
    void publish() { head_.store(written_, std::memory_order_release); }
    bool unpublished() const { return head_.load(std::memory_order_relaxed) != written_; }
    // The consumer.
    bool pop(Look & look) {
        const uint32_t at = tail_.load(std::memory_order_relaxed);
        if (at == head_.load(std::memory_order_acquire)) return false;
        look = items_[at];
        tail_.store((at + 1) & (N - 1), std::memory_order_release);
        return true;
    }
    bool empty() const { return tail_.load(std::memory_order_acquire) == head_.load(std::memory_order_acquire); }

private:
    static_assert((N & (N - 1)) == 0, "a power of two, so that the index is masked");
    Look items_[N] = {};
    alignas(32) std::atomic<uint32_t> head_{0};
    uint32_t written_ = 0, seen_tail_ = 0;   // the producer's alone
    alignas(32) std::atomic<uint32_t> tail_{0};
};

struct Report {
    Resource kind;
    const void * key;
    uintptr_t base;
    uint32_t generation;
    bool since = false;   // as Look's
};

struct VerifierCounts {
    uint64_t bytes = 0;      // hashed by the worker
    uint32_t released = 0;   // jobs voided because a block was released
    uint32_t dropped = 0;    // reports that found no room
};

// A queue between one thread that pushes and one that pops.
template <class T, uint32_t N>
class Ring {
public:
    bool push(const T & value) {
        const uint32_t at = head_.load(std::memory_order_relaxed);
        const uint32_t next = (at + 1) % N;
        if (next == tail_.load(std::memory_order_acquire)) return false;
        items_[at] = value;
        head_.store(next, std::memory_order_release);
        return true;
    }
    bool pop(T & value) {
        const uint32_t at = tail_.load(std::memory_order_relaxed);
        if (at == head_.load(std::memory_order_acquire)) return false;
        value = items_[at];
        tail_.store((at + 1) % N, std::memory_order_release);
        return true;
    }

private:
    static_assert((N & (N - 1)) == 0, "a power of two, so that % is a mask");
    T items_[N] = {};
    std::atomic<uint32_t> head_{0}, tail_{0};
};

class Verifier {
public:
    static constexpr uint32_t QUEUE = 512;
    static constexpr uint32_t LOOKS = 4096;            // three frames of 99th Street's kept draws
    static constexpr size_t PIECE = 16 * 1024;         // the most releasing() waits for
    static constexpr size_t UNMAPPABLE = 64 * 1024;    // blocks under this stay mapped when freed

    // The device layer's thread. False when the queue is full.
    bool submit(Job job);
    // The game thread. A sample to look at, seen by the worker after the next publish_looks. False when full.
    bool note(Look look) {
        look.release = releases_.load(std::memory_order_relaxed);
        return looks_.push(look);
    }
    void publish_looks() { looks_.publish(); }
    bool looks_unpublished() const { return looks_.unpublished(); }
    bool looks_waiting() const { return !looks_.empty(); }
    // The worker: every job and every published look.
    void run();
    // The device layer's thread.
    bool next_report(Report & report) { return reports_.pop(report); }
    VerifierCounts take_counts();
    // Any thread, before a block of that many bytes is freed.
    void releasing(size_t bytes);

private:
    enum class Result { Same, Differs, Released };
    Result check(const Range & range, uint32_t release);
    void look();

    Ring<Job, QUEUE> jobs_;
    LookRing<LOOKS> looks_;
    Ring<Report, 64> reports_;
    std::atomic<uint32_t> releases_{0};
    std::atomic<uint32_t> reading_{0};
    std::atomic<uint32_t> bytes_{0}, released_{0}, dropped_{0};
};

}  // namespace jet2::device
