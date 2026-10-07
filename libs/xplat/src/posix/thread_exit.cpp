// Why this is per-OS: SDL3 can only end a thread by returning from its thread function; the Xbox kernel's
// PsTerminateSystemThread must end the calling thread from deep inside guest code (see src/win32/thread_exit.cpp).
// SDL's POSIX threads are pthreads (external/SDL/src/thread/pthread/SDL_systhread.c), so pthread_exit is the
// counterpart. As on Windows, what SDL does when a thread function returns is skipped, so the SDL_Thread record and
// the thread's SDL thread-local storage are never freed; acceptable for the handful of threads a game creates. The
// thread was detached first (xplat.h requires it). On Linux, pthread_exit unwinds the thread's C++ frames; the
// translated game code and the kernel hold no object that minds (their frames hold no destructors that must not run).
#include <pthread.h>

#include <cstdint>

#include "xplat/xplat.h"

extern "C" void xplat_thread_exit(int code) {
    pthread_exit(reinterpret_cast<void*>(intptr_t(code)));
}
