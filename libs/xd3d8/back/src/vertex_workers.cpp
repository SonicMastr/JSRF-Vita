// The vertex-program worker pool (vertex_workers.h; spec M3b §4.5 "Cost").
#include "xd3d8_back/vertex_workers.h"

#include <algorithm>

namespace xd3d8::detail {
namespace {

// How long a waiting thread polls before it sleeps on the condition variable: longer than the usual gap between two of
// the title's programmable draws (about 60 us), far shorter than a frame.
constexpr uint64_t kSpinNs = 500'000;
// Polling reads the clock only every this many checks; a clock read costs more than an atomic load.
constexpr unsigned kChecksPerClockRead = 256;
constexpr size_t kMaxWorkers = 4;
constexpr size_t kWorkerStackBytes = 256 * 1024;   // a ProgramWorkspace lives on the heap; the stack holds little

// Polls `done()` for up to kSpinNs. True as soon as it holds.
template <typename Done>
bool poll_briefly(Done done) {
    const uint64_t deadline = xplat_monotonic_ns() + kSpinNs;
    for (unsigned checks = 1;; ++checks) {
        if (done()) return true;
        xplat_cpu_relax();   // PAUSE: leaves the core to its other hardware thread while this one spins
        if (checks % kChecksPerClockRead == 0 && xplat_monotonic_ns() > deadline) return done();
    }
}

}  // namespace

size_t default_worker_count(int cpu_count) {
    if (cpu_count <= 1) return 0;
    return std::min(size_t(cpu_count - 1), kMaxWorkers);
}

VertexWorkers::VertexWorkers(size_t worker_count) {
    mutex_ = xplat_mutex_create();
    work_ready_ = xplat_cond_create();
    work_done_ = xplat_cond_create();
    starts_.resize(worker_count);
    for (size_t i = 0; i < worker_count; ++i) {
        starts_[i] = WorkerStart{this, i + 1};   // thread 0 is run()'s caller
        xplat_thread* t = xplat_thread_create(&worker_main, &starts_[i], kWorkerStackBytes, "xd3d8 vertex worker");
        if (!t) break;   // fewer workers only means less help; run() works with any number, none included
        threads_.push_back(t);
    }
}

VertexWorkers::~VertexWorkers() {
    xplat_mutex_lock(mutex_);
    stopping_ = true;
    job_serial_.store(job_serial_.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
    xplat_cond_broadcast(work_ready_);
    xplat_mutex_unlock(mutex_);
    for (xplat_thread* t : threads_) xplat_thread_join(t);
    xplat_cond_destroy(work_done_);
    xplat_cond_destroy(work_ready_);
    xplat_mutex_destroy(mutex_);
}

int VertexWorkers::worker_main(void* start) {
    const WorkerStart& s = *static_cast<WorkerStart*>(start);
    s.pool->work(s.thread);
    return 0;
}

void VertexWorkers::work(size_t thread) {
    uint32_t seen = 0;
    for (;;) {
        wait_for_job(seen);
        if (stopping_) break;
        seen = job_serial_.load(std::memory_order_relaxed);
        run_parts(thread);
        xplat_mutex_unlock(mutex_);
    }
    xplat_mutex_unlock(mutex_);
}

void VertexWorkers::wait_for_job(uint32_t seen) {
    // Polling never consumes job data. The lock below acquires its publication
    // (M3b worker contract); seq_cst barriers in every Cortex-A9 poll add no ordering.
    poll_briefly([&] { return job_serial_.load(std::memory_order_relaxed) != seen; });
    xplat_mutex_lock(mutex_);
    // Publishing happens under mutex_, so checking here cannot miss a broadcast.
    while (job_serial_.load(std::memory_order_relaxed) == seen && !stopping_) xplat_cond_wait(work_ready_, mutex_);
}

void VertexWorkers::run_parts(size_t thread) {
    while (next_part_ < part_count_) {
        const uint32_t part = next_part_++;
        const Job job = job_;
        void* const context = context_;
        const uint32_t first = part * part_size_;
        const uint32_t count = std::min(part_size_, total_ - first);
        xplat_mutex_unlock(mutex_);
        job(context, first, count, thread);
        xplat_mutex_lock(mutex_);
        // The mutex also publishes this part's results to run()'s caller, which takes it before returning.
        // Writers are serialized by mutex_; no exclusive RMW is needed.
        const auto done = parts_done_.load(std::memory_order_relaxed) + 1;
        parts_done_.store(done, std::memory_order_relaxed);
        if (done == part_count_) xplat_cond_signal(work_done_);
    }
}

void VertexWorkers::wait_for_parts() {
    if (parts_done_.load(std::memory_order_relaxed) == part_count_) return;
    xplat_mutex_unlock(mutex_);
    // The count is a hint; reacquiring mutex_ publishes every part's ordinary stores.
    poll_briefly([&] { return parts_done_.load(std::memory_order_relaxed) == part_count_; });
    xplat_mutex_lock(mutex_);
    while (parts_done_.load(std::memory_order_relaxed) != part_count_) xplat_cond_wait(work_done_, mutex_);
}

void VertexWorkers::run(Job job, void* context, uint32_t total, uint32_t part_size) {
    if (total == 0) return;
    part_size = std::max(part_size, 1u);
    const uint32_t parts = (total + part_size - 1) / part_size;
    if (threads_.empty() || parts == 1) {
        // Nobody to share with: run the parts here, without the pool's locking.
        for (uint32_t first = 0; first < total; first += part_size) job(context, first, std::min(part_size, total - first), 0);
        return;
    }
    xplat_mutex_lock(mutex_);
    job_ = job;
    context_ = context;
    total_ = total;
    part_size_ = part_size;
    part_count_ = parts;
    next_part_ = 0;
    parts_done_.store(0, std::memory_order_relaxed);
    job_serial_.store(job_serial_.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
    xplat_cond_broadcast(work_ready_);
    run_parts(0);   // the caller takes parts too
    wait_for_parts();
    xplat_mutex_unlock(mutex_);
}

}  // namespace xd3d8::detail
