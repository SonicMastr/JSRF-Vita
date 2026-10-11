// Razor User's Guide v3.600 GPU setup: load capture module before GXM, then
// heartbeat after the final display scene and before display queue submission.
// Installed vitaGL gxm.c's display scene passes its framebuffer sync to
// sceGxmBeginScene. Its queue uses back as oldBuffer and previous front as
// newBuffer (gxm.c vglSwapBuffers). Match that previous front for the heartbeat,
// as vitaGL's HAVE_RAZOR path does. No private callback layout is assumed.
#include <psp2/gxm.h>
#include <psp2/sysmodule.h>
#include <psp2/razor_capture.h>
#include <psp2/kernel/clib.h>
#include <xplat/profile.h>

namespace {
bool capture_loaded = false;
bool capture_owned = false;
struct DisplaySurface {
    SceGxmColorSurface color{};
    SceGxmSyncObject* sync = nullptr;
};
// Installed driver source shared.h DISPLAY_MAX_BUFFER_COUNT = 5.
DisplaySurface display_surfaces[5];
unsigned display_frame = 0;
}

namespace {
int initialize_capture(const SceGxmInitializeParams* params,
                       int (*initialize)(const SceGxmInitializeParams*)) {
    const int perf_result = xplat::profile_initialize();
    if (perf_result < 0) {
        sceClibPrintf("Razor CPU module load failed: 0x%08X\n", unsigned(perf_result));
        return perf_result;
    }
    capture_loaded = sceSysmoduleIsLoaded(SCE_SYSMODULE_RAZOR_CAPTURE) >= 0;
    if (!capture_loaded) {
        const int result = sceSysmoduleLoadModule(SCE_SYSMODULE_RAZOR_CAPTURE);
        if (result < 0) {
            sceClibPrintf("Razor GPU module load failed: 0x%08X\n", unsigned(result));
            xplat::profile_shutdown();
            return result;
        }
        capture_loaded = capture_owned = true;
    }
    const int result = initialize(params);
    if (result < 0 && capture_owned) {
        (void)sceSysmoduleUnloadModule(SCE_SYSMODULE_RAZOR_CAPTURE);
        capture_loaded = capture_owned = false;
    }
    if (result >= 0) {
        sceClibPrintf("Razor CPU/GPU capture hooks enabled\n");
    } else {
        xplat::profile_shutdown();
        sceClibPrintf("Razor GXM initialization failed: 0x%08X\n", unsigned(result));
    }
    return result;
}
}

extern "C" int __real_sceGxmInitialize(const SceGxmInitializeParams*);
extern "C" int __wrap_sceGxmInitialize(const SceGxmInitializeParams* params) {
    return initialize_capture(params,__real_sceGxmInitialize);
}
// Verified archive init_gxm calls VshInitialize, while SDL's unused gxm_init
// calls Initialize. Both must load capture before the actual GXM initializer.
extern "C" int __real_sceGxmVshInitialize(const SceGxmInitializeParams*);
extern "C" int __wrap_sceGxmVshInitialize(const SceGxmInitializeParams* params) {
    return initialize_capture(params,__real_sceGxmVshInitialize);
}

extern "C" int __real_sceGxmTerminate();
extern "C" int __wrap_sceGxmTerminate() {
    const int result = __real_sceGxmTerminate();
    if (result >= 0 && capture_owned) {
        (void)sceSysmoduleUnloadModule(SCE_SYSMODULE_RAZOR_CAPTURE);
        capture_loaded = capture_owned = false;
    }
    if (result >= 0) {
        xplat::profile_shutdown();
        for (auto& surface : display_surfaces) surface.sync = nullptr;
        display_frame = 0;
    }
    return result;
}

extern "C" int __real_sceGxmBeginScene(SceGxmContext*, unsigned, const SceGxmRenderTarget*,
    const SceGxmValidRegion*, SceGxmSyncObject*, SceGxmSyncObject*, const SceGxmColorSurface*,
    const SceGxmDepthStencilSurface*);
extern "C" int __wrap_sceGxmBeginScene(SceGxmContext* context, unsigned flags,
    const SceGxmRenderTarget* target, const SceGxmValidRegion* region, SceGxmSyncObject* vertex,
    SceGxmSyncObject* fragment, const SceGxmColorSurface* color, const SceGxmDepthStencilSurface* depth) {
    const int result = __real_sceGxmBeginScene(context,flags,target,region,vertex,fragment,color,depth);
    if (result >= 0 && fragment && color) {
        for (auto& surface : display_surfaces) {
            if (surface.sync == fragment || !surface.sync) {
                surface.color = *color;
                surface.sync = fragment;
                return result;
            }
        }
        sceClibPrintf("Razor GPU display surface table exhausted\n");
    }
    return result;
}

extern "C" int __real_sceGxmDisplayQueueAddEntry(SceGxmSyncObject*,SceGxmSyncObject*,const void*);
extern "C" int __wrap_sceGxmDisplayQueueAddEntry(SceGxmSyncObject* old_buffer,
                                               SceGxmSyncObject* new_buffer,const void* callback) {
    for (const auto& surface : display_surfaces) {
      if (capture_loaded && surface.sync && surface.sync == new_buffer) {
        ++display_frame;
        if (JSRF_RAZOR_GPU_FRAME && display_frame == JSRF_RAZOR_GPU_FRAME) {
            sceRazorGpuCaptureSetTriggerNextFrame("host0:jsrf-razor-gpu.sgx");
            sceClibPrintf("Razor GPU trigger at display frame %u\n",display_frame);
        }
        const int result = sceGxmPadHeartbeat(&surface.color,new_buffer);
        if (result < 0) sceClibPrintf("Razor GPU heartbeat failed: 0x%08X\n",unsigned(result));
        break;
      }
    }
    xplat::profile_frame();
    return __real_sceGxmDisplayQueueAddEntry(old_buffer,new_buffer,callback);
}
