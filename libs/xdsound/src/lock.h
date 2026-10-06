#pragma once
// One lock for the whole of xdsound (plan Task 10, fix round 1).
//
// The original serialises every DSOUND call with a single critical section: CDirectSoundBuffer_GetCurrentPosition
// (behind 0x0019F1F4), CDirectSoundBuffer_Lock (0x0019ECF8) and CDirectSound_GetCaps (0x0019E64D) all open with
// DirectSoundEnterCriticalSection() and leave through RtlLeaveCriticalSection(0x001BA050). The game calls DSOUND from
// several threads: CRI's driver functions are reached through the function table at 0x0022DC90 (Stop 0x00141640 at
// 0x0022DC94, the position poll 0x001417B0 at 0x0022DCA0) from the ADX server and vsync threads, while ADXT start/stop
// come from game code. CRI's own lock hooks (0x0013B0A0 / 0x0013B0E0) only raise a thread's priority, which does not
// exclude anything on a multi-core host, so xdsound has to do it.
//
// Every entry point of xdsound (the 50 replaced functions) takes an ApiLock first thing and holds it for its whole
// body. The detail:: helpers (update, rebase, as_buffer) are lock-free internals that run only under it. xdsound never
// calls guest code. The kernel calls into xdsound only through the mix clock's DPC (spec M6-D2, mix_engine.h), which
// takes the mixer lock and never this one; this lock is taken before the mixer lock, never after. So it takes part in
// no lock-order cycle with the kernel's own locks: the log, pool and clock calls made while holding it, and the
// KeInitializeTimerEx / KeInitializeDpc / KeSetTimer of the mix clock's start (DirectSoundCreate), never wait for
// anything that waits for this lock.
#include <mutex>

namespace xdsound::detail {

inline std::mutex& api_mutex() {
    static std::mutex mutex;
    return mutex;
}

class ApiLock {
public:
    ApiLock() : guard_(api_mutex()) {}

private:
    std::lock_guard<std::mutex> guard_;
};

}  // namespace xdsound::detail
