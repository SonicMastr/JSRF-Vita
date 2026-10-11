#include <xplat/profile.h>
#include <cstdint>
#include <psp2/sysmodule.h>

// Public libperf prototypes (Razor User's Guide v3.600 CPU setup, libperf
// reference); present in VitaSDK db/360/ScePerf.yml and ScePerf_stub, but
// omitted from its installed psp2/perf.h. No SDK header/library is copied.
extern "C" int sceRazorCpuPushMarkerWithHud(const char*, uint32_t, uint32_t);
extern "C" int sceRazorCpuPopMarker();
extern "C" int sceRazorCpuSync();

namespace xplat {
namespace {
bool perf_ready = false;
bool perf_owned = false;
}

int profile_initialize() {
    if (perf_ready) return 0;
    // Razor User's Guide v3.600, CPU setup: libperf must be loaded before
    // custom frame boundaries and markers. Importing its stubs is insufficient.
    if (sceSysmoduleIsLoaded(SCE_SYSMODULE_PERF) < 0) {
        const int result = sceSysmoduleLoadModule(SCE_SYSMODULE_PERF);
        if (result < 0) return result;
        perf_owned = true;
    }
    perf_ready = true;
    return 0;
}

void profile_shutdown() {
    if (perf_owned) (void)sceSysmoduleUnloadModule(SCE_SYSMODULE_PERF);
    perf_ready = perf_owned = false;
}

bool profile_push(const char* label) {
    // SCE_RAZOR_COLOR_CYAN, SCE_RAZOR_MARKER_DISABLE_HUD: trace only.
    return sceRazorCpuPushMarkerWithHud(label, 0x80ffff00, 0) >= 0;
}
void profile_pop() { (void)sceRazorCpuPopMarker(); }
void profile_frame() { (void)sceRazorCpuSync(); }
} // namespace xplat
