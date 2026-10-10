#include <xplat/profile.h>
#include <cstdint>

// Public libperf prototypes (Razor User's Guide v3.600 CPU setup, libperf
// reference); present in VitaSDK db/360/ScePerf.yml and ScePerf_stub, but
// omitted from its installed psp2/perf.h. No SDK header/library is copied.
extern "C" int sceRazorCpuPushMarkerWithHud(const char*, uint32_t, uint32_t);
extern "C" int sceRazorCpuPopMarker();
extern "C" int sceRazorCpuSync();

namespace xplat {
bool profile_push(const char* label) {
    // SCE_RAZOR_COLOR_CYAN, SCE_RAZOR_MARKER_DISABLE_HUD: trace only.
    return sceRazorCpuPushMarkerWithHud(label, 0x80ffff00, 0) >= 0;
}
void profile_pop() { (void)sceRazorCpuPopMarker(); }
void profile_frame() { (void)sceRazorCpuSync(); }
} // namespace xplat
