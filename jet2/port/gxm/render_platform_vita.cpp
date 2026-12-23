// create_vita_render_platform (render_platform.h): libgxm's life (context_vita.h), the semaphores the ring and the GPU
// progress sleep on, and the render thread.
#include <memory>
#include <string>

#include <jet2_platform.h>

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

private:
    VitaContext context_;   // destroyed after the thread has ended
    RenderThread thread_;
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
