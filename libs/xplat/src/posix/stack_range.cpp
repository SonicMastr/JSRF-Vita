// Why this is per-OS: see src/win32/stack_range.cpp. The 32-bit form is not implemented on POSIX yet: the lockstep hash
// then cannot normalise stack pointers into host stacks there. The full-width form, which spec M18-D4.1's entry check
// compares a local's address with, comes from the thread's attributes on Linux (glibc's pthread_getattr_np, which for
// the process main thread reports the stack the kernel grows under RLIMIT_STACK).
#include <pthread.h>

#include "xplat/xplat.h"

extern "C" int xplat_thread_stack_range(uint32_t*, uint32_t*) {
    return 0;
}

extern "C" int xplat_thread_host_stack_range(uintptr_t* low, uintptr_t* high) {
#if defined(__linux__)
    if (!low || !high) return 0;
    pthread_attr_t attr;
    if (pthread_getattr_np(pthread_self(), &attr) != 0) return 0;
    void* stack = nullptr;
    size_t size = 0;
    const int got = pthread_attr_getstack(&attr, &stack, &size);
    pthread_attr_destroy(&attr);
    if (got != 0 || !stack || size == 0) return 0;
    // pthread_attr_getstack gives the lowest address of the stack and its size (guard pages excluded).
    *low = reinterpret_cast<uintptr_t>(stack);
    *high = *low + size;
    return 1;
#else
    (void)low;
    (void)high;
    return 0;
#endif
}

extern "C" int xplat_stack_committed_bytes(uintptr_t, uintptr_t, size_t*) { return 0; }
