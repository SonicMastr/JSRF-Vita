// Why this is per-OS: SDL3 can only change the calling thread's priority (SDL_SetCurrentThreadPriority); spec M18-D4.6's
// priority boost changes the recorder thread's from the game thread. Windows opens the thread by its id
// (xplat_thread_current_id() is GetCurrentThreadId there) and sets the level with SDL's own mapping
// (external/SDL/src/thread/windows/SDL_systhread.c: LOW -> LOWEST, HIGH -> HIGHEST, TIME_CRITICAL -> TIME_CRITICAL).
#include <windows.h>

#include "common/thread_handle.h"

namespace xplat::detail {

int set_thread_priority_by_id(uint64_t id, xplat_placement placement) {
    int value = THREAD_PRIORITY_NORMAL;
    switch (placement.desktop_level) {
        case XPLAT_PRIORITY_LOW: value = THREAD_PRIORITY_LOWEST; break;
        case XPLAT_PRIORITY_NORMAL: value = THREAD_PRIORITY_NORMAL; break;
        case XPLAT_PRIORITY_HIGH: value = THREAD_PRIORITY_HIGHEST; break;
        case XPLAT_PRIORITY_TIME_CRITICAL: value = THREAD_PRIORITY_TIME_CRITICAL; break;
    }
    HANDLE thread = OpenThread(THREAD_SET_LIMITED_INFORMATION, FALSE, DWORD(id));
    if (!thread) return 0;
    const BOOL ok = SetThreadPriority(thread, value);
    CloseHandle(thread);
    return ok ? 1 : 0;
}

}  // namespace xplat::detail
