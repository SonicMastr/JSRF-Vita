// What the device needs from the render thread's half of the renderer. The Vita implementation is
// create_vita_render_platform, which that half provides (its context, wake and sink files); the PC tests have their own
// (jet2/port/tests/device).
//
// Order of use: the platform is created first (libgxm initialised), then the device maps its memory through memory(),
// loads the shader bank, and calls start() once.
#pragma once

#include <atomic>
#include <cstdint>
#include <memory>

#include "bank.h"
#include "frame_memory.h"
#include "gpu_progress.h"
#include "memory.h"
#include "resources.h"
#include "ring.h"
#include "scan_queue.h"
#include "wake.h"

struct SDL_Window;

namespace jet2::gxm {

// What the render thread works with. All references stay valid until join() has returned.
struct RenderThreadSetup {
    Ring& ring;                       // Player's: ring.h, decode.h
    GpuProgress& progress;            // complete() every presented frame (gpu_progress.h)
    Staging& staging;                 // release() of the blocks in create records
    ResourceWorker& worker;           // resources.h
    const Bank& bank;                 // the open shader bank, for the program cache (programs.h)
    jet2gxm::MemoryDevice& memory;    // for the render thread's own blocks
    uint32_t width, height;           // of the window's picture (CreateVulkan's arguments)
    const Bank* reference_bank;       // the frame compare's second programs (JET2_REFERENCE_BANK), or null
    LookupLog* lookups;               // where the program cache asks for the vertex programs the bank lacks
    // Where the mean of the frames' vertex jobs is written, for the recording half (scene_times.h publish_vertex_job).
    std::atomic<uint32_t>* vertex_job_us = nullptr;
};

class RenderPlatform {
public:
    virtual ~RenderPlatform() = default;
    virtual jet2gxm::MemoryDevice& memory() = 0;
    virtual std::unique_ptr<WakeSignal> make_wake_signal(const char* name) = 0;
    // Starts the render thread, which plays the ring into the libgxm sink (Player::run) until the shutdown record.
    // False (with a logged reason) if it cannot start; then nothing was started.
    virtual bool start(const RenderThreadSetup& setup) = 0;
    // Waits for the thread, after the shutdown record has been played.
    virtual void join() = 0;
    // Starts a thread of low priority that runs `queue.run()` (scan_queue.h). False: none, and the device thread scans
    // itself.
    virtual bool start_scan_thread(ScanQueue& queue) {
        (void)queue;
        return false;
    }
    // Waits for it, after queue.stop().
    virtual void join_scan_thread() {}
    // Starts a thread that runs `main(argument)` on any core but the game's, below the threads that have one
    // (platform/src/placement.cpp): the renderer's recording half (backend.h). False: none, and the device layer's
    // thread records its draws itself.
    virtual bool start_encode_thread(void (*main)(void*), void* argument) {
        (void)main, (void)argument;
        return false;
    }
    // Waits for it, after it was told to stop.
    virtual void join_encode_thread() {}
};

// The Vita's platform, provided by the render thread's half. Initialises libgxm; null (with a logged reason) on failure.
std::unique_ptr<RenderPlatform> create_vita_render_platform(SDL_Window* window, uint32_t width, uint32_t height);

}  // namespace jet2::gxm
