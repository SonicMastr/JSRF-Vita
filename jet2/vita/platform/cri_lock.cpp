// CRI's lock (adxm_lock 0x0013B0A0, adxm_unlock 0x0013B0E0) as a real lock.
//
// The original is written for the Xbox's one CPU: adxm_lock raises the caller's priority and resumes the "safe"
// thread (adxm_safe_proc 0x0013B180, a loop that only counts), and adxm_unlock suspends it again. While that thread
// is runnable no CRI thread of lower priority runs, which is the whole lock. Here that excludes nobody (the other
// threads run on other cores), and the kernel cannot suspend a running thread (NtSuspendThread, spec M3a-R4), so the
// safe thread spun for ever; when the scheduler put it on CPU3 it starved the D3D recorder there and the game
// waited on the recorder without end (found on the device). jet2/vita/patch_source.py replaces the two bodies with
// calls of these, and the safe thread stays as it is created: suspended.
//
// The lock is recursive, as the original's level counter is, and held by one thread at a time across every core.
#include <mutex>

namespace {
// Never destroyed: CRI's threads may still take it while the process ends.
std::recursive_mutex& cri_mutex() {
    static std::recursive_mutex* const mutex = new std::recursive_mutex;
    return *mutex;
}
}  // namespace

extern "C" void jet2_cri_lock() { cri_mutex().lock(); }
extern "C" void jet2_cri_unlock() { cri_mutex().unlock(); }
