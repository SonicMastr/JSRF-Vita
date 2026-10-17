#include "gxm/m17/vita/razor_vita.h"

#include <psp2/sysmodule.h>

#include <cstdio>

namespace rhi::gxm::m17::vita {

namespace {

// Loads `module` unless it already is; returns whether this call loaded it (so unload() owes it).
// sceSysmoduleIsLoaded returns SCE_SYSMODULE_LOADED (0) for a loaded module and an error for an unloaded one.
bool load_module(SceSysmoduleModuleId module, const char* name, bool& owned, std::string& err) {
    owned = false;
    if (sceSysmoduleIsLoaded(module) == SCE_SYSMODULE_LOADED) return true;
    const int status = sceSysmoduleLoadModule(module);
    if (status < 0) {
        char message[128];
        std::snprintf(message, sizeof message, "Razor: loading %s failed: 0x%08X", name, unsigned(status));
        err = message;
        return false;
    }
    owned = true;
    return true;
}

}  // namespace

bool RazorModules::load(int (*start_profile)(), std::string& err) {
    if (active_) return true;
    if (!load_module(SCE_SYSMODULE_RAZOR_HUD, "SCE_SYSMODULE_RAZOR_HUD", hud_owned_, err) ||
        !load_module(SCE_SYSMODULE_RAZOR_CAPTURE, "SCE_SYSMODULE_RAZOR_CAPTURE", capture_owned_, err)) {
        unload(nullptr);
        return false;
    }
    if (start_profile) {
        const int status = start_profile();
        if (status < 0) {
            char message[128];
            std::snprintf(message, sizeof message, "Razor: starting libperf failed: 0x%08X", unsigned(status));
            err = message;
            unload(nullptr);
            return false;
        }
        profile_started_ = true;
    }
    active_ = true;
    return true;
}

void RazorModules::unload(void (*stop_profile)()) {
    if (profile_started_ && stop_profile) stop_profile();
    profile_started_ = false;
    if (capture_owned_) (void)sceSysmoduleUnloadModule(SCE_SYSMODULE_RAZOR_CAPTURE);
    if (hud_owned_) (void)sceSysmoduleUnloadModule(SCE_SYSMODULE_RAZOR_HUD);
    capture_owned_ = hud_owned_ = false;
    active_ = false;
}

}  // namespace rhi::gxm::m17::vita
