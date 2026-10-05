// Why this is per-OS: SDL3 has no API for another thread's registers. The lockstep watchdog (spec M4b-D10) names the
// instruction a guest thread holding the run token is stuck at. SDL's thread id on Windows is GetCurrentThreadId()
// (SDL_GetCurrentThreadID), which OpenThread takes.
#include <windows.h>

#include "xplat/xplat.h"

extern "C" int xplat_thread_sample_pc(uint64_t thread_id, uint64_t* pc) {
    HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE,
                               DWORD(thread_id));
    if (!thread) return 0;
    int ok = 0;
    // GetThreadContext of a running thread is unreliable: it must be suspended while its registers are read.
    if (SuspendThread(thread) != DWORD(-1)) {
        CONTEXT context{};
        context.ContextFlags = CONTEXT_CONTROL;
        if (GetThreadContext(thread, &context)) {
#if defined(_M_IX86)
            *pc = context.Eip;
#else
            *pc = context.Rip;
#endif
            ok = 1;
        }
        ResumeThread(thread);
    }
    CloseHandle(thread);
    return ok;
}
