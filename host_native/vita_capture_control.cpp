#include "vita_capture_control.h"

#if JSRF_RAZOR_GPU_CAPTURE_FRAME < 0
#error "GPU capture frame must be zero or positive"
#elif JSRF_RAZOR_GPU_CAPTURE_FRAME > 0
#if !defined(__vita__) || !defined(JSRF_ENABLE_RAZOR) || !defined(JSRF_RAZOR_GPU_TRACE)
#error "Automatic GPU capture requires a Vita GPU-only Razor build"
#endif
#include <psp2/razor_capture.h>
#endif

namespace host {
bool VitaCaptureControl::frame_presented(uint64_t successful_frames) {
#if JSRF_RAZOR_GPU_CAPTURE_FRAME > 0
    if (requested_ || successful_frames != uint64_t(JSRF_RAZOR_GPU_CAPTURE_FRAME)) return false;
    requested_ = true;
    // Installed psp2/razor_capture.h and Razor guide v3.600 p.164: a void
    // request for the next frame. HAVE_DEVKIT's driver owns its heartbeat.
    sceRazorGpuCaptureSetTriggerNextFrame("host0:jsrf-razor-gpu.sgx");
    return true;
#else
    (void)successful_frames;
    return false;
#endif
}
}
