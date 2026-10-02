// Why this is per-OS: SDL3 can only end a thread by returning from its thread function. The Xbox kernel's
// PsTerminateSystemThread must end the calling thread from deep inside guest code that never returns (XAPI's
// thread startup at 0x00147EBB calls it directly; spec M2 §4.3), so Windows' ExitThread is used. The thread was
// detached first (xplat.h requires it); SDL's small per-thread record is then never freed, which is acceptable
// for the handful of threads a game creates.
#include <windows.h>

#include "xplat/xplat.h"

extern "C" void xplat_thread_exit(int code) {
    ExitThread(DWORD(code));
}
