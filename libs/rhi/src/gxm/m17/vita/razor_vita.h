#pragma once
// M17-D2: the Razor contract under JSRF_VITA_RAZOR. vitaGL's HAVE_RAZOR path used to cover it; a gxm process never
// initializes vitaGL, so the renderer owns it:
//  - before sceGxmInitialize, load SCE_SYSMODULE_RAZOR_HUD and SCE_SYSMODULE_RAZOR_CAPTURE (a module already loaded is
//    kept and stays loaded) and start libperf (xplat::profile_initialize, passed in as `start_profile`);
//  - sceGxmPadHeartbeat after the frame's last scene and before sceGxmDisplayQueueAddEntry (display_vita.cpp), with
//    the CPU frame boundary sceRazorCpuSync (xplat::profile_frame) just before it, once a displayed frame: a Razor CPU
//    capture stops only there (M18 T6.0);
//  - unload the modules this process loaded only after sceGxmTerminate, and on an init failure too.
// Sources: spec M17-D2 (SDK tools guide, Razor sections ST:183, :300-303 and :364) and the SDK's gxm/context.h, which
// documents sceGxmPadHeartbeat as called "after the last scene of your frame, before adding a display queue entry".
#include <string>

namespace rhi::gxm::m17::vita {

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
