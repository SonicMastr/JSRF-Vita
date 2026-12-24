// gpu::CreateGxmDevice: the GXM device on the Vita, with the render thread's platform and the port's paths. The host
// chooses it with --renderer gxm (the choosing function stands with the null device's).
#include <psp2/kernel/threadmgr.h>

#include <cstdlib>
#include <utility>

#include <jet2_platform.h>

#include "gpu_gxm.h"
#include "host.h"

namespace jet2::gxm {

namespace {

// The bank (tools/jet2shaders/build_bank.py) is built on the user's machine from the game's shaders and is not part
// of the VPK.
constexpr const char* kBankPath = "ux0:data/jsrf/bank.jet2gxm";
// Where the sources the bank has not are written (platform_main.cpp names it in the userdata folder).
constexpr const char* kMissPath = "shader_misses.txt";

void log_line(const char* line) { HostLog("%s", line); }

}  // namespace

}  // namespace jet2::gxm

namespace gpu {

Device* CreateGxmDevice(SDL_Window* window, UINT width, UINT height) {
    SceKernelThreadInfo thread{};
    thread.size = sizeof thread;
    if (sceKernelGetThreadInfo(sceKernelGetThreadId(), &thread) >= 0) {
        const char here = 0;
        HostLog("gxm: made on a thread with %u of its %u stack bytes left",
                static_cast<unsigned>(&here - static_cast<const char*>(thread.stack)),
                static_cast<unsigned>(thread.stackSize));
    }
    std::unique_ptr<jet2::gxm::RenderPlatform> platform = jet2::gxm::create_vita_render_platform(window, width, height);
    if (!platform) return nullptr;
    jet2::gxm::GxmOptions options;
    const char* bank = std::getenv("JET2_BANK");
    options.bank_path = bank ? bank : jet2::gxm::kBankPath;
    const char* misses = std::getenv("JET2_MISS_FILE");
    options.miss_path = misses ? misses : jet2::gxm::kMissPath;
    // The frame compare: a second bank whose programs the shot frames are drawn again with (GxmOptions).
    const char* reference = std::getenv("JET2_REFERENCE_BANK");
    if (reference) options.reference_bank_path = reference;
    options.log = jet2::gxm::log_line;
    options.staging_alloc = jet2::alloc_unset;
    options.staging_free = jet2::free_unset;
    return jet2::gxm::make_gxm_device(std::move(platform), options, width, height).release();
}

}  // namespace gpu
