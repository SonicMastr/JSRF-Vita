// The scans of new textures and meshes (scans.h) on a thread of their own, so that a cut to a new scene does not hold up
// the device thread while it scans. The device thread pushes a job with the staging block its Recorder made (a second
// owner of it, frame_memory.h), the scan thread computes the results from the block, and the device thread takes them
// back once a frame and writes them into the object. Until then the object says "not known" (objects.h).
//
// One device thread and one scan thread. The jobs go through a ring that neither takes a lock on, so the scan thread,
// which has a low priority, can never hold up the device thread.
#pragma once

#include <atomic>
#include <cstdint>
#include <deque>
#include <memory>
#include <vector>

#include "frame_memory.h"
#include "gpu.h"
#include "scans.h"
#include "wake.h"

namespace jet2::gxm {

struct ScanJob {
    // What the results are for; null once the object is released or written over. The device thread's alone.
    gpu::Texture* texture = nullptr;
    gpu::Geometry* geometry = nullptr;

    // The input. The scan thread reads it; nothing writes it after push.
    bool is_texture = false;
    void* block = nullptr;          // the staging block, released by the scan thread
    uint32_t bytes = 0;             // of the block, for the bound
    gpu::TextureDesc desc{};        // a texture's
    bool census = false;            // scan_texture's
    uint32_t stride = 0, vertex_count = 0, index_count = 0;   // a mesh's
    uint64_t address_wanted = 0;
    RunSettings runs;
    uint32_t float_control = 0;     // the device thread's FPSCR (float_control below)
    uint32_t created_frame = 0;     // for the log

    // The results: the device thread reads them once `done`.
    TextureScan texture_scan;
    GeometryScan geometry_scan;
    uint32_t us = 0;                // the time the scan took
    std::atomic<bool> done{false};
};

// The calling thread's floating-point control register (the Vita's FPSCR: flush to zero and rounding), 0 elsewhere. The
// scan thread sets the device thread's, so that its results are the device thread's bit for bit.
uint32_t float_control();
void set_float_control(uint32_t value);

class ScanQueue {
public:
    static constexpr uint32_t kSlots = 1024;   // jobs pushed and not yet run; a power of two

    // `limit_bytes`: the most block bytes that may wait to be scanned.
    ScanQueue(Staging& staging, WakeSignal& wake, uint64_t limit_bytes);
    // Releases the blocks of the jobs never run. The scan thread must have ended.
    ~ScanQueue();

    // ---- the device thread ----
    bool has_room(uint32_t bytes) const;       // a job of this block size may be pushed
    void push(std::unique_ptr<ScanJob> job);   // only after has_room
    // The oldest job, once it is run; null when there is none or it is not.
    std::unique_ptr<ScanJob> take_done();
    void stop();                               // run returns after the job under way

    // ---- the scan thread (or a test, by hand) ----
    bool run_one();   // false: no job waits
    void run();       // until stop; sleeps while no job waits

private:
    Staging& staging_;
    WakeSignal& wake_;
    const uint64_t limit_bytes_;
    std::deque<std::unique_ptr<ScanJob>> pending_;   // pushed and not yet taken, oldest first: the device thread's
    ScanJob* ring_[kSlots] = {};
    std::atomic<uint32_t> head_{0};   // jobs pushed: written by the device thread
    std::atomic<uint32_t> tail_{0};   // jobs run: written by the scan thread
    // Bytes since the start, of the jobs pushed and of the jobs run: their difference waits. 32 bits, which wrap (the
    // difference stays right, it is far below 4 GB): clang calls libatomic for 64, which the port does not link.
    uint32_t pushed_bytes_ = 0;                    // the device thread's
    std::atomic<uint32_t> done_bytes_{0};
    std::atomic<bool> stopping_{false};
    std::vector<gpu::SubData> levels_;             // the scan thread's
};

}  // namespace jet2::gxm
