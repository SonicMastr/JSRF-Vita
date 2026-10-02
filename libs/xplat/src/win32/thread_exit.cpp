// Why this is per-OS: SDL3 can only end a thread by returning from its thread function. The Xbox kernel's
// PsTerminateSystemThread must end the calling thread from deep inside guest code that never returns (XAPI's
// thread startup at 0x00147EBB calls it directly; spec M2 §4.3), so the CRT's _endthreadex is used. It is the
// counterpart of _beginthreadex, which SDL's thread start routine itself calls (SDL_systhread.c, RunThread via
// RunThreadViaBeginThreadEx). _endthreadex releases what _beginthreadex set up: the reference it took on the
// module, and the COM apartment the CRT initialized for the thread, if any (UCRT startup/thread.cpp,
// common_end_thread). The thread was detached first (xplat.h requires it). Exiting from inside the thread
// function skips what SDL does when that function returns, so three things are never freed: the SDL_Thread
// record, the thread's SDL thread-local-storage block (SDL_CleanupTLS in SDL_thread.c), and the waitable-timer
// handle that xplat_sleep_ns created on that thread (SDL_systimer.c). That is acceptable for the handful of
// threads a game creates.
#include <process.h>
#include <windows.h>

#include "xplat/xplat.h"

extern "C" void xplat_thread_exit(int code) {
    _endthreadex(unsigned(code));
}
