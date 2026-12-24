#include "verify_thread.h"

#include <windows.h>

#include <jet2_platform.h>

namespace jet2::device {

namespace {

HANDLE s_wake;

DWORD WINAPI verify_thread(void * verifier) {
    for (;;) {
        WaitForSingleObject(s_wake, INFINITE);
        static_cast<Verifier *>(verifier)->run();
    }
}

}  // namespace

bool start_verify_thread(Verifier & verifier) {
    // a count of one is enough: run() takes every job there is
    s_wake = CreateSemaphoreA(nullptr, 0, 1, nullptr);
    if (!s_wake) return false;
    // Worker: CPU2 (or the fourth core too, with the device thread), priority 140 in the common queue, below every
    // per-core thread (platform placement.cpp)
    jet2::set_next_thread_role(jet2::Role::Worker);
    const HANDLE thread = CreateThread(nullptr, 64 * 1024, verify_thread, &verifier, 0, nullptr);
    if (!thread) return false;
    SetThreadPriority(thread, THREAD_PRIORITY_LOWEST);
    return true;
}

void wake_verify_thread() { ReleaseSemaphore(s_wake, 1, nullptr); }   // false when it is already to wake: fine

}  // namespace jet2::device
