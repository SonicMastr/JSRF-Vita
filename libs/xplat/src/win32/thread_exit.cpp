// Why this is per-OS: SDL3 can only end a thread by returning from its thread function. The Xbox kernel's
// PsTerminateSystemThread must end the calling thread from deep inside guest code that never returns (XAPI's
// thread startup at 0x00147EBB calls it directly; spec M2 §4.3), so the CRT's _endthreadex is used. It is the
// matching call because SDL starts its threads with _beginthreadex, and with the static CRT (/MT) ExitThread
// would skip the CRT's per-thread cleanup (thread_local destructors, the per-thread CRT data). The thread was
// detached first (xplat.h requires it); SDL's small per-thread SDL_Thread record, which SDL frees when the thread
// function returns, is then never freed. That is acceptable for the handful of threads a game creates.
#include <process.h>
#include <windows.h>

#include "xplat/xplat.h"

extern "C" void xplat_thread_exit(int code) {
    _endthreadex(unsigned(code));
}
