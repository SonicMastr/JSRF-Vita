// The thread routines of the game and of Jet2's host that the platform can name without editing them: they have
// external linkage, so weak references find them when they are linked in, and are null when they are not.
//
// C units (CRI/adx_mwin.c) keep their C names; the C++ ones are declared as their definitions are, since a decorated
// name depends on the parameters only.
#include <jet2_platform.h>

extern "C" {
__attribute__((weak)) void adxm_safe_proc(void);
__attribute__((weak)) void AdxmVsyncProc(void);
__attribute__((weak)) void AdxmVsyncProc2_MAYBE(void);
__attribute__((weak)) void adxm_mwidle_proc(void);
}
__attribute__((weak)) DWORD EventThreadProc(void*);           // MUSASHI/Thread.cpp
__attribute__((weak)) DWORD AlertableEventThreadProc(void*);  // MUSASHI/CAlertableThread.cpp
__attribute__((weak)) DWORD ScanThread(void*);                // JSRF/Graffiti/GraffitiTagSave.cpp
__attribute__((weak)) void PictureThread();                   // JSRF/Graffiti/GraffitiMenuTypes.cpp
// Jet2's MixerThread is in an anonymous namespace; the thread functions recognise it by its priority instead.

namespace jet2 {
namespace {

template <class F>
void add(F* routine, Role role, const char* name) {
    if (routine) register_thread_routine(reinterpret_cast<const void*>(routine), role, name);
}

}  // namespace

void register_game_threads() {
    add(&adxm_safe_proc, Role::AdxSafe, "CRI ADX server (adxm_safe_proc)");
    add(&AdxmVsyncProc, Role::AdxVsync0, "CRI ADX vsync 0 (AdxmVsyncProc)");
    add(&AdxmVsyncProc2_MAYBE, Role::AdxVsync1, "CRI ADX vsync 1 (AdxmVsyncProc2)");
    add(&adxm_mwidle_proc, Role::AdxIdle, "CRI ADX idle (adxm_mwidle_proc)");
    add(&EventThreadProc, Role::Worker, "MUSASHI event thread (EventThreadProc)");
    add(&AlertableEventThreadProc, Role::FileStream, "MUSASHI file loader (AlertableEventThreadProc)");
    add(&ScanThread, Role::Graffiti, "graffiti tag scan (ScanThread)");
    add(&PictureThread, Role::Graffiti, "graffiti pictures (PictureThread)");
}

}  // namespace jet2
