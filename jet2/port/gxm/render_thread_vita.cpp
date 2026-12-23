#include "errors.h"
#include "render_thread_vita.h"

#include <psp2/kernel/threadmgr.h>

#include <cstdio>
#include <cstring>
#include <memory>

#include "decode.h"
#include "gxm_sink.h"
#include "programs_vita.h"
#include "render_loop.h"

namespace jet2::gxm {
namespace {

// The sink and the program cache are on the heap: their tables are about 230 KB, and as locals they ran past the
// bottom of a 128 KB stack at the first push (first device run of --renderer gxm).
constexpr SceSize kStackBytes = 256u << 10;

std::string kernel_error(const char* what, int status) {
    char text[96];
    std::snprintf(text, sizeof text, "gxm: %s: 0x%08X", what, static_cast<unsigned>(status));
    return text;
}

void log_stack(const RenderThreadArgs& args) {
    SceKernelThreadInfo info{};
    info.size = sizeof info;
    if (args.log == nullptr || sceKernelGetThreadInfo(sceKernelGetThreadId(), &info) < 0) return;
    const char here = 0;
    char text[96];
    std::snprintf(text, sizeof text, "gxm: render thread stack %p, %u bytes, %u used", info.stack,
                  static_cast<unsigned>(info.stackSize),
                  static_cast<unsigned>(static_cast<const char*>(info.stack) + info.stackSize - &here));
    args.log(args.log_context, text);
}

// Between looks at the ring while the GPU still has a presented frame (render_loop.h).
void nap(void*) { note_result("sceKernelDelayThread", sceKernelDelayThread(200)); }

}  // namespace

bool place_thread_by_affinity(SceUID thread, const ThreadPlacement& placement) {
    return sceKernelChangeThreadCpuAffinityMask(thread, placement.cpu_mask) >= 0;
}

int RenderThread::entry(SceSize, void* argument) {
    // sceKernelStartThread copied the pointer's bytes to the new thread's stack.
    RenderThread* self = nullptr;
    std::memcpy(&self, argument, sizeof self);
    self->run();
    return 0;
}

void RenderThread::run() {
    // Destroyed in reverse: the sink frees its arenas after its shutdown waited for the GPU, then the cache releases
    // the patched programs.
    GxmPatcher patcher(args_.context->patcher());
    const auto programs = std::make_unique<ProgramCache>(setup_->bank, patcher);

    SinkConfig config;
    config.context = args_.context->context();
    config.render_targets = args_.context->render_targets();
    args_.context->display(config.display);
    config.notification_words = args_.context->notification_words();
    config.log = args_.log;
    config.log_context = args_.log_context;
    const auto sink = std::make_unique<GxmSink>(
        config, SinkServices{setup_->memory, setup_->staging, setup_->worker, setup_->bank, *programs, setup_->progress});
    log_stack(args_);
    initialized_ = sink->init(error_);
    note_result("sceKernelSignalSema", sceKernelSignalSema(ready_, 1));
    if (!initialized_) return;

    Player player(setup_->ring, *sink);
    render_loop(player, setup_->ring, *sink, &nap, nullptr);
}

bool RenderThread::start(const RenderThreadArgs& args, std::string& err) {
    args_ = args;
    setup_.emplace(*args.setup);
    ready_ = sceKernelCreateSema("gxm-render-ready", 0, 0, 1, nullptr);
    if (ready_ < 0) {
        err = kernel_error("sceKernelCreateSema", ready_);
        return false;
    }
    thread_ = sceKernelCreateThread("gxm-render", &RenderThread::entry, args.placement.priority, kStackBytes, 0,
                                    args.placement.cpu_mask, nullptr);
    if (thread_ < 0) {
        err = kernel_error("sceKernelCreateThread", thread_);
        join();
        return false;
    }
    if (args.place != nullptr && !args.place(thread_, args.placement) && args.log != nullptr)
        args.log(args.log_context, "gxm: the render thread's placement was refused; it keeps the one it was made with");

    RenderThread* self = this;
    const int started = sceKernelStartThread(thread_, sizeof self, &self);
    if (started < 0) {
        err = kernel_error("sceKernelStartThread", started);
        note_result("sceKernelDeleteThread", sceKernelDeleteThread(thread_));
        thread_ = -1;
        join();
        return false;
    }
    note_result("sceKernelWaitSema", sceKernelWaitSema(ready_, 1, nullptr));
    if (initialized_) return true;
    err = error_;
    join();
    return false;
}

void RenderThread::join() {
    if (thread_ >= 0) {
        int status = 0;
        note_result("sceKernelWaitThreadEnd", sceKernelWaitThreadEnd(thread_, &status, nullptr));
        note_result("sceKernelDeleteThread", sceKernelDeleteThread(thread_));
        thread_ = -1;
    }
    if (ready_ >= 0) {
        note_result("sceKernelDeleteSema", sceKernelDeleteSema(ready_));
        ready_ = -1;
    }
}

}  // namespace jet2::gxm
