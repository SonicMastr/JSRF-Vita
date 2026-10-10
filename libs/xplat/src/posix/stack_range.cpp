// Why this is per-OS: see src/win32/stack_range.cpp. Not implemented on POSIX yet: the lockstep hash then cannot
// normalise stack pointers, and deterministic runs are not comparable there.
#include "xplat/xplat.h"

extern "C" int xplat_thread_stack_range(uint32_t*, uint32_t*) {
    return 0;
}

extern "C" int xplat_thread_host_stack_range(uintptr_t*, uintptr_t*) { return 0; }
extern "C" int xplat_stack_committed_bytes(uintptr_t, uintptr_t, size_t*) { return 0; }
