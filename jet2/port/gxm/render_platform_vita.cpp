// create_vita_render_platform (render_platform.h): libgxm's life (context_vita.h), the semaphores the ring and the GPU
// progress sleep on, and the render thread.
#include <memory>
#include <string>

#include <jet2_platform.h>
#include <psp2/kernel/threadmgr.h>

#include "../profile/core_load.h"
#include "context_vita.h"
#include "errors.h"
#include "gpu_live_vita.h"
#include "razor_vita.h"
#include "host.h"
#include "render_platform.h"
#include "render_thread_vita.h"
#include "wake_vita.h"

namespace jet2::gxm {
namespace {

void log_line(void*, const char* line) { HostLog("%s", line); }

// sceKernelStartThread copied the queue's address to the new thread's stack.
int scan_main(SceSize, void* argument) {
    (*static_cast<ScanQueue**>(argument))->run();
    return 0;
}

struct EncodeStart {
    void (*main)(void*);
    void* argument;
};

int encode_entry(SceSize, void* argument) {
    const EncodeStart start = *static_cast<const EncodeStart*>(argument);   // the kernel's copy on this thread's stack
    start.main(start.argument);
    return 0;
}

class VitaRenderPlatform final : public RenderPlatform {
public:
    bool create(std::string& err) {
        set_error_log(&log_line, nullptr);
        load_razor_capture();   // before sceGxmInitialize
        load_gpu_live();        // likewise
        return context_.create(ContextSizes{}, &log_line, nullptr, err);
    }

    jet2gxm::MemoryDevice& memory() override { return context_.memory(); }

    std::unique_ptr<WakeSignal> make_wake_signal(const char* name) override {
        auto wake = std::make_unique<SemaWake>();
        std::string err;
        if (wake->create(name, err)) return wake;
        HostLog("gxm: %s", err.c_str());
        return nullptr;
    }

    bool start(const RenderThreadSetup& setup) override {
        RenderThreadArgs args;
        args.context = &context_;
        args.setup = &setup;
        args.log = &log_line;
        // the placement table's render role: CPU1, or CPU2 when the Direct3D device thread has CPU1 (spec M30-D11)
        const jet2::Placement placement = jet2::placement_for(jet2::Role::Render, jet2::cpu3_usable());
        args.placement = {placement.priority, static_cast<int>(placement.cpu_mask)};
        std::string err;
        if (thread_.start(args, err)) return true;
        HostLog("%s", err.c_str());
        return false;
    }

    void join() override { thread_.join(); }

    // The placement table's scan role: below every thread with a deadline, on the cores that idle at a cut. It sleeps
    // on the queue's event flag while nothing new is made.
    bool start_scan_thread(ScanQueue& queue) override {
        const jet2::Placement placement = jet2::placement_for(jet2::Role::Scan, jet2::cpu3_usable());
        scan_thread_ = sceKernelCreateThread("gxm-scan", &scan_main, placement.priority, placement.stack_bytes, 0,
                                             static_cast<int>(placement.cpu_mask), nullptr);
        if (!note_result("sceKernelCreateThread", scan_thread_)) return false;
        jet2::profile::core_load_thread(scan_thread_, "gxm-scan");
        ScanQueue* self = &queue;
        if (note_result("sceKernelStartThread", sceKernelStartThread(scan_thread_, sizeof self, &self))) return true;
        note_result("sceKernelDeleteThread", sceKernelDeleteThread(scan_thread_));
        scan_thread_ = -1;
        return false;
    }

    void join_scan_thread() override {
        if (scan_thread_ < 0) return;
        int status = 0;
        note_result("sceKernelWaitThreadEnd", sceKernelWaitThreadEnd(scan_thread_, &status, nullptr));
        note_result("sceKernelDeleteThread", sceKernelDeleteThread(scan_thread_));
        scan_thread_ = -1;
    }

    // The placement table's encode role: any core but the game's, in the common queue. Without the fourth core the
    // device thread records the draws itself (backend.h): the other three have no time for it.
    bool start_encode_thread(void (*main)(void*), void* argument) override {
        if (!jet2::cpu3_usable()) return false;
        const jet2::Placement placement = jet2::placement_for(jet2::Role::Encode, true);
        encode_thread_ = sceKernelCreateThread("gxm-encode", &encode_entry, placement.priority, placement.stack_bytes, 0,
                                               static_cast<int>(placement.cpu_mask), nullptr);
        if (!note_result("sceKernelCreateThread", encode_thread_)) return false;
        jet2::profile::core_load_thread(encode_thread_, "gxm-encode");
        EncodeStart start{main, argument};
        if (note_result("sceKernelStartThread", sceKernelStartThread(encode_thread_, sizeof start, &start))) return true;
        note_result("sceKernelDeleteThread", sceKernelDeleteThread(encode_thread_));
        encode_thread_ = -1;
        return false;
    }

    void join_encode_thread() override {
        if (encode_thread_ < 0) return;
        int status = 0;
        note_result("sceKernelWaitThreadEnd", sceKernelWaitThreadEnd(encode_thread_, &status, nullptr));
        note_result("sceKernelDeleteThread", sceKernelDeleteThread(encode_thread_));
        encode_thread_ = -1;
    }

private:
    VitaContext context_;   // destroyed after the thread has ended
    RenderThread thread_;
    SceUID scan_thread_ = -1;
    SceUID encode_thread_ = -1;
};

}  // namespace

// The window is SDL's and only names the screen; libgxm draws to display buffers of its own, so the host must not
// make an SDL renderer for it. The picture's size arrives again with start() and each EndFrame.
std::unique_ptr<RenderPlatform> create_vita_render_platform(SDL_Window*, uint32_t, uint32_t) {
    auto platform = std::make_unique<VitaRenderPlatform>();
    std::string err;
    if (platform->create(err)) return platform;
    HostLog("%s", err.c_str());
    return nullptr;
}

}  // namespace jet2::gxm
