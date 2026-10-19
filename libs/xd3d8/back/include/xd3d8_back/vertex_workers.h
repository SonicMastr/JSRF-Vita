#pragma once
// A small pool of persistent threads that share one draw's vertex-program work (spec M3b §4.5 "Cost", risk M3b-R1).
//
// run() splits the items [0, total) into parts; the workers and the calling thread claim parts one at a time until
// none is left, and run() returns once every part is finished, so to the caller it looks as if it had done the work
// itself. Each part writes only its own items' results, so the result does not depend on which thread ran which part:
// the output is the same, bit for bit, as with no workers at all.
//
// Waiting: a worker that has finished a job keeps polling for the next one for a short while (kSpinNs in the .cpp)
// before it sleeps on a condition variable. The title records a programmable draw every few tens of microseconds, and
// waking a sleeping thread costs about as much as a draw's share of the work.
#include <xplat/xplat.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace xd3d8::detail {

class VertexWorkers {
public:
    // One part: items [first, first + count). `thread` is 0 for the thread that called run() and 1..worker_count()
    // for the workers, so a job can keep scratch space per thread.
    using Job = void (*)(void* context, uint32_t first, uint32_t count, size_t thread);

    explicit VertexWorkers(size_t worker_count);
    ~VertexWorkers();   // stops the workers and waits for them to end
    VertexWorkers(const VertexWorkers&) = delete;
    VertexWorkers& operator=(const VertexWorkers&) = delete;

    size_t worker_count() const { return threads_.size(); }

    // Runs job(context, ...) over [0, total) in parts of part_size items (the last part may be shorter) and returns
    // when all of them are done. One caller at a time: xd3d8 calls it only from the recording thread, the one that
    // runs the recorder's packets (spec M18-D4.1), and a job reads the draw's vertex bytes through its view.
    void run(Job job, void* context, uint32_t total, uint32_t part_size);

private:
    struct WorkerStart {
        VertexWorkers* pool;
        size_t thread;
    };
    static int worker_main(void* start);
    void work(size_t thread);
    void wait_for_job(uint32_t seen);       // returns with mutex_ held
    void run_parts(size_t thread);          // called and returns with mutex_ held
    void wait_for_parts();                  // called and returns with mutex_ held

    std::vector<xplat_thread*> threads_;
    std::vector<WorkerStart> starts_;
    xplat_mutex* mutex_ = nullptr;
    xplat_cond* work_ready_ = nullptr;      // a job was published, or the pool is stopping
    xplat_cond* work_done_ = nullptr;       // the job's last part finished

    // The current job; written by run() and read by the workers, all under mutex_.
    Job job_ = nullptr;
    void* context_ = nullptr;
    uint32_t total_ = 0, part_size_ = 1, part_count_ = 0, next_part_ = 0;
    bool stopping_ = false;
    // Also read without the lock, by threads polling before they sleep; changed only under mutex_.
    // Equality is only a wake hint: run() completes all parts before the next
    // publication. Wrapping cannot lose queued work; there is no job queue.
    // Use native 32-bit loads on Cortex-A9 instead of exclusive doubleword loads.
    std::atomic<uint32_t> job_serial_{0};   // +1 for every published job (and once more to stop)
    std::atomic<uint32_t> parts_done_{0};
};

// The number of workers the game's pool gets for `cpu_count` logical cores: one per core beyond the game thread, at
// most four (the title's work splits well four ways; more threads would only add waking costs).
size_t default_worker_count(int cpu_count);

}  // namespace xd3d8::detail
