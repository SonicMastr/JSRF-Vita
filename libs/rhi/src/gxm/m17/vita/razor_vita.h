#pragma once
// M17-D2: the Razor contract under JSRF_VITA_RAZOR. vitaGL's HAVE_RAZOR path used to cover it; a gxm process never
// initializes vitaGL, so the renderer owns it:
//  - before sceGxmInitialize, load SCE_SYSMODULE_RAZOR_HUD and SCE_SYSMODULE_RAZOR_CAPTURE (a module already loaded is
//    kept and stays loaded) and, in a CPU-capture build, start libperf (xplat::profile_initialize, passed in as
//    `start_profile`);
//  - sceGxmPadHeartbeat after the frame's last scene and before sceGxmDisplayQueueAddEntry (display_vita.cpp), with,
//    in a CPU-capture build, the CPU frame boundary sceRazorCpuSync (xplat::profile_frame) just before it, once a
//    displayed frame: a Razor CPU capture stops only there (M18 T6.0);
//  - unload the modules this process loaded only after sceGxmTerminate, and on an init failure too.
// A GPU-timing build (JSRF_VITA_RAZOR_GPU_TRACE) loads the modules and makes the heartbeat but neither starts libperf
// nor syncs a CPU frame: CPU and GPU traces share the PA hardware (Razor User's Guide v3.600 pp.193-194), the README's
// GPU-timing build omits CPU frame synchronization, and the GLES2 path gates its libperf the same way
// (gles2/context_vita.cpp). choose_profile_hooks() below is that rule.
// Sources: spec M17-D2 (SDK tools guide, Razor sections ST:183, :300-303 and :364) and the SDK's gxm/context.h, which
// documents sceGxmPadHeartbeat as called "after the last scene of your frame, before adding a display queue entry".
#include <string>

namespace rhi::gxm::m17::vita {

// What a build captures under Razor (libs/xplat/CMakeLists.txt): nothing (JSRF_VITA_RAZOR off), CPU traces
// (JSRF_VITA_RAZOR), or GPU hardware timings (JSRF_VITA_RAZOR_GPU_TRACE as well).
enum class RazorCapture { none, cpu, gpu_timing };

// The libperf calls a device under Razor makes: start and stop (xplat::profile_initialize / profile_shutdown) and the
// CPU frame boundary (xplat::profile_frame, sceRazorCpuSync). Null: not made.
struct ProfileHooks {
    int (*start)() = nullptr;
    void (*stop)() = nullptr;
    void (*frame)() = nullptr;
};

// Each hook `given` names (a test's DeviceOptions), else xplat's in a CPU-capture build and none otherwise: a GPU-timing
// build makes no libperf call at all (see the top of this file).
inline ProfileHooks choose_profile_hooks(const ProfileHooks& given, RazorCapture capture, const ProfileHooks& xplat) {
    const ProfileHooks defaults = capture == RazorCapture::cpu ? xplat : ProfileHooks{};
    ProfileHooks hooks;
    hooks.start = given.start ? given.start : defaults.start;
    hooks.stop = given.stop ? given.stop : defaults.stop;
    hooks.frame = given.frame ? given.frame : defaults.frame;
    return hooks;
}

class RazorModules {
public:
    // Loads the two modules, then calls `start_profile` when it is not null (a negative result fails). On a failure
    // everything this call loaded is unloaded again and `err` names the module or the profile start.
    bool load(int (*start_profile)(), std::string& err);
    // Unloads, in reverse order, the modules load() loaded, and calls `stop_profile` (xplat::profile_shutdown) when
    // load() started the profile. Call it after sceGxmTerminate. Harmless when nothing is loaded.
    void unload(void (*stop_profile)());
    // True from a successful load() until unload(): the process is running under the Razor contract.
    bool active() const { return active_; }

private:
    bool hud_owned_ = false, capture_owned_ = false;
    bool profile_started_ = false;
    bool active_ = false;
};

}  // namespace rhi::gxm::m17::vita
