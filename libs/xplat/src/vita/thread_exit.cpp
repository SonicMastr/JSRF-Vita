// Why this is per-OS: SDL3 can only end a thread by returning from its thread function; the Xbox kernel's
// PsTerminateSystemThread must end the calling thread from deep inside guest code (see src/win32/thread_exit.cpp).
// SDL's Vita threads are kernel threads (external/SDL/src/thread/vita/SDL_systhread.c, sceKernelCreateThread), so the
// kernel's own exit is the counterpart: it ends and deletes the calling thread. As on Windows, what SDL does when a
// thread function returns is skipped, so the SDL_Thread record and the thread's SDL thread-local storage are never
// freed; acceptable for the handful of threads a game creates. The thread was detached first (xplat.h requires it).
#include <psp2/kernel/threadmgr.h>

#include "xplat/xplat.h"

extern "C" void xplat_thread_exit(int code) {
    sceKernelExitDeleteThread(code);
    for (;;) {
    }   // not reached: the call does not return, which the compiler cannot know
}
