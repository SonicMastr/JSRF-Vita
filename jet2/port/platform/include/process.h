// <process.h>: the C runtime's way of starting a thread, which Jet2's host uses for its own threads (sound mixer,
// vblank, watchdog). It is CreateThread with another signature.
#pragma once
#include <windows.h>

static inline uintptr_t _beginthreadex(void* security, unsigned stack, unsigned (*routine)(void*), void* parameter,
                                       unsigned flags, unsigned* id) {
    return (uintptr_t)KernelCreateThread((SECURITY_ATTRIBUTES*)security, stack, (LPTHREAD_START_ROUTINE)routine,
                                         parameter, flags, (DWORD*)id);
}
