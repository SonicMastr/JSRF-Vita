#include "render_thread_vita.h"

#include <psp2/gxm.h>
#include <psp2/kernel/threadmgr.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>

#include "../profile/cpu_counters.h"
#include "decode.h"
#include "errors.h"
#include "gpu_live_vita.h"
#include "gxm_sink.h"
#include "programs_vita.h"
#include "razor_vita.h"
#include "render_loop.h"
#include "scene_times.h"
#include "wake_vita.h"

namespace jet2::gxm {
namespace {

// The sink and the program cache are on the heap: their tables are about 230 KB, and as locals they ran past the
// bottom of a 128 KB stack at the first push (first device run of --renderer gxm).
constexpr SceSize kStackBytes = 256u << 10;

// Once a frame is queued for display: Razor's capture of one frame, its live metrics and this thread's event counters,
// when any was asked for.
void presented(uint32_t frame) {
    razor_presented(frame);
    gpu_live_presented(frame);
    jet2_cpu_counters_frame(JET2_COUNTERS_RENDER);
}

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

constexpr uint32_t kFirstTimeWord = 16;   // of the notification region, past the sink's frame words

struct Waiter {
    SceneTimes* times;
    SceneTimes::Stage stage;
};

int waiter_entry(SceSize, void* argument) {
    const Waiter waiter = *static_cast<const Waiter*>(argument);   // the kernel's copy on this thread's stack
    waiter.times->wait_stage(waiter.stage);
    return 0;
}

void start_waiter(SceUID& thread, const char* name, SceneTimes& times, SceneTimes::Stage stage) {
    // Priority 95, one above the render thread's 96: with the Direct3D device thread on (spec M30-D11) the renderer
    // shares core 2 with these two, there is no time slicing between equal priorities, and a waiter that had to wait
    // for the renderer to sleep would stamp the GPU's time late. A waiter runs for microseconds a scene.
    thread = sceKernelCreateThread(name, &waiter_entry, 95, 16u << 10, 0, SCE_KERNEL_CPU_MASK_USER_2, nullptr);
    Waiter waiter{&times, stage};
    if (thread < 0 || !note_result("sceKernelStartThread", sceKernelStartThread(thread, sizeof waiter, &waiter)))
        note_result("sceKernelCreateThread", thread);
}

static_assert(kFirstTimeWord >= GxmSink::kNotificationWords &&
              kFirstTimeWord + SceneTimes::kWords <= 512,   // the region's words (Graphics guide 3.9)
              "the region holds both");

// jet2_render_halt's: the ring of the running render thread (null: none), the request and the answer.
std::atomic<Ring*> g_ring{nullptr};
std::atomic<bool> g_halt{false}, g_halted{false};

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
    const auto programs =
        std::make_unique<ProgramCache>(setup_->bank, patcher, setup_->reference_bank, setup_->lookups);

    SinkConfig config;
    config.context = args_.context->context();
    config.render_targets = args_.context->render_targets();
    args_.context->display(config.display);
    config.notification_words = args_.context->notification_words();
    config.log = args_.log;
    config.log_context = args_.log_context;
    config.presented = &presented;
    config.shot_folder = std::getenv("JET2_SHOT_DIR");
    config.census = census_wanted();
    const char* depth_store = std::getenv("JET2_GXM_DEPTH_STORE");
    config.never_store_depth = depth_store != nullptr && std::strcmp(depth_store, "never") == 0;
    if (config.never_store_depth && args_.log != nullptr)
        args_.log(args_.log_context, "gxm: depth buffers are never stored (JET2_GXM_DEPTH_STORE=never, a measurement)");
    // The scenes' times: two threads on CPU2 that sleep until the GPU reaches a notification.
    SemaWake vertex_wake, fragment_wake;
    std::string wake_error;
    std::unique_ptr<SceneTimes> times;
    SceUID waiters[SceneTimes::kStages] = {-1, -1};
    if (vertex_wake.create("gxm-time-vertex", wake_error) && fragment_wake.create("gxm-time-fragment", wake_error)) {
        times = std::make_unique<SceneTimes>(config.notification_words + kFirstTimeWord, vertex_wake, fragment_wake);
        start_waiter(waiters[SceneTimes::kVertex], "gxm-time-vertex", *times, SceneTimes::kVertex);
        start_waiter(waiters[SceneTimes::kFragment], "gxm-time-fragment", *times, SceneTimes::kFragment);
    } else if (args_.log != nullptr) {
        args_.log(args_.log_context, wake_error.c_str());
    }
    const auto sink = std::make_unique<GxmSink>(config, SinkServices{setup_->memory, setup_->staging, setup_->worker,
                                                                     setup_->bank, *programs, setup_->progress,
                                                                     times.get()});
    const char* skipped_pass = std::getenv("JET2_GXM_SKIP_PASS");
    sink->skip_pass(pass_type_named(skipped_pass));
    if (pass_type_named(skipped_pass) != PassType::kCount && args_.log != nullptr)
        args_.log(args_.log_context, "gxm: the draws of one pass type are left out (JET2_GXM_SKIP_PASS, a measurement)");
    log_stack(args_);
    initialized_ = sink->init(error_);
    note_result("sceKernelSignalSema", sceKernelSignalSema(ready_, 1));
    if (initialized_) {
        Player player(setup_->ring, *sink);
        // --shot-frames; a reference bank (JET2_REFERENCE_BANK) draws each a second time with its programs, and without
        // one JET2_GXM_DISCARD=check draws it a second time with the alpha test kept
        std::vector<uint32_t> shots;
        for (const char* at = std::getenv("JET2_SHOT_FRAMES"); at != nullptr && *at != 0;) {
            char* end = nullptr;
            shots.push_back(static_cast<uint32_t>(std::strtoul(at, &end, 10)));
            at = end != at && *end == ',' ? end + 1 : nullptr;
        }
        const char* discard = std::getenv("JET2_GXM_DISCARD");
        const bool check = discard != nullptr && std::strcmp(discard, "check") == 0;
        player.set_shots(std::move(shots), setup_->reference_bank != nullptr ? ShotCompare::kReferencePrograms
                                           : check ? ShotCompare::kAlphaRules
                                                   : ShotCompare::kNone);
        g_ring.store(&setup_->ring);
        render_loop(player, setup_->ring, *sink, &nap, nullptr, &g_halt);
        g_ring.store(nullptr);
    }
    const bool halted = g_halt.load();
    if (halted) {
        sink->shutdown();   // the scene ended and the GPU idle
        note_result("sceGxmDisplayQueueFinish", sceGxmDisplayQueueFinish());
    }
    if (times) times->stop();   // the sink's shutdown has waited for the GPU: every notification is written
    for (const SceUID waiter : waiters) {
        if (waiter < 0) continue;
        int status = 0;
        note_result("sceKernelWaitThreadEnd", sceKernelWaitThreadEnd(waiter, &status, nullptr));
        note_result("sceKernelDeleteThread", sceKernelDeleteThread(waiter));
    }
    if (halted) {
        // The process is about to end: nothing here may call libgxm again, and nothing is freed under the GPU.
        if (args_.log != nullptr) args_.log(args_.log_context, "gxm: render thread stopped for the process to end");
        g_halted.store(true);
        for (;;) sceKernelDelayThread(1000000);
    }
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

// Stops the render thread between two records, so that no thread is inside libgxm when the process ends (a run on the
// devkit crashed there, with the render thread in sceGxmEndScene). Returns when it has, or after 1.5 s.
extern "C" void jet2_render_halt(void) {
    using namespace jet2::gxm;
    Ring* const ring = g_ring.load();
    if (ring == nullptr) return;
    g_halt.store(true);
    ring->wake_consumer();
    for (int i = 0; i < 150 && !g_halted.load(); ++i) sceKernelDelayThread(10000);
}
