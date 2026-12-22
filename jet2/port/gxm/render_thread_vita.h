// The render thread: it owns the context from start() until the Shutdown record, and plays the ring into the sink.
//
// Where it runs: CPU1 at priority 96, in that CPU's own queue (System Internals Guide, "Thread management": 64 to 127
// are per-CPU queues, 128 to 191 the shared one). Both are given to sceKernelCreateThread; a started thread's affinity
// cannot be changed (M18 facts §7). The port's platform layer may place the thread itself through PlaceThread, which is
// called before the thread starts.
#pragma once

#include <psp2/kernel/cpu.h>
#include <psp2/types.h>

#include <atomic>
#include <cstdint>
#include <string>

#include "bank.h"
#include "context_vita.h"
#include "frame_memory.h"
#include "ring.h"
#include "sink_resources.h"
#include "wake_vita.h"

namespace jet2::gxm {

struct ThreadPlacement {
    int priority = 96;
    int cpu_mask = SCE_KERNEL_CPU_MASK_USER_1;
};

// Applies `placement` to a thread that has not been started. False when it was refused.
using PlaceThread = bool (*)(SceUID thread, const ThreadPlacement& placement);
// The direct implementation: sceKernelChangeThreadCpuAffinityMask (the priority is the one the thread was made with).
bool place_thread_by_affinity(SceUID thread, const ThreadPlacement& placement);

struct RenderThreadArgs {
    VitaContext* context = nullptr;
    Ring* ring = nullptr;
    const SemaWake* consumer_wake = nullptr;   // the ring's, for the time spent asleep
    Staging* staging = nullptr;
    const Bank* bank = nullptr;
    const ShaderRefs* shaders = nullptr;
    std::atomic<uint32_t>* completed_serial = nullptr;
    Resources::Log log = nullptr;
    void* log_context = nullptr;
    ThreadPlacement placement;
    PlaceThread place = &place_thread_by_affinity;
};

class RenderThread {
public:
    RenderThread() = default;
    ~RenderThread() { join(); }
    RenderThread(const RenderThread&) = delete;
    RenderThread& operator=(const RenderThread&) = delete;

    // Returns once the sink is ready; false and `err` when it could not be made, with the thread ended.
    bool start(const RenderThreadArgs& args, std::string& err);
    // Ends with the Shutdown record: call Recorder::shutdown() first, or this waits for ever.
    void join();

private:
    static int entry(SceSize size, void* argument);
    void run();

    RenderThreadArgs args_;
    SceUID thread_ = -1;
    SceUID ready_ = -1;       // signalled once the sink's init has finished
    bool initialized_ = false;
    std::string error_;
};

}  // namespace jet2::gxm
