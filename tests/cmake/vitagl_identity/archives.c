/* Stand-ins for vitaGL archives, built by the host compiler so the host nm lists their imports
   (tests/cmake/vitagl_identity). PROFILE selects which imports one object has:
     0  none, as a production archive;
     1  HAVE_DEVKIT/HAVE_RAZOR's capture salvage and heartbeat, and HAVE_CPU_TRACER's CPU frame sync (razor-cpu);
     2  the same without the CPU frame sync (razor-gpu). */
#if PROFILE != 0
void sceRazorGpuCaptureEnableSalvage(const char* path);
void sceGxmPadHeartbeat(void* surface, void* sync);
#endif
#if PROFILE == 1
void sceRazorCpuSync(void);
#endif

void vgl_stand_in(void) {
#if PROFILE != 0
    sceRazorGpuCaptureEnableSalvage("ux0:data/stand-in.sgx");
    sceGxmPadHeartbeat(0, 0);
#endif
#if PROFILE == 1
    sceRazorCpuSync();
#endif
}
