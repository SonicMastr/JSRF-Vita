// Microsoft's <intrin.h>, as much of it as the game, the host and the XDK's headers use: the interlocked functions, a
// pause and the clock. It stands before Jet2's two (host/posix, x64/posix), which are for x86-64 and AArch64.
#pragma once

#include <arm_neon.h>

// Atomics are for aligned addresses on every system, but the build tells clang to trust no pointer's alignment
// (-fmax-type-align=1). It would then call libatomic, which VitaSDK does not have. So the alignment is said here, and
// the __sync builtins are used, which rely on it; __atomic_exchange_n does not.
#define JET2_COUNT(address) ((int volatile *)__builtin_assume_aligned((void *)(address), 4))
#define JET2_PLACE(address) ((void * volatile *)__builtin_assume_aligned((void *)(address), 4))

// these two give the new value, the others the old one
#define _InterlockedIncrement(count) __sync_add_and_fetch(JET2_COUNT(count), 1)
#define _InterlockedDecrement(count) __sync_sub_and_fetch(JET2_COUNT(count), 1)

#define _InterlockedExchangeAdd(count, added) __sync_fetch_and_add(JET2_COUNT(count), (int)(added))
#define _InterlockedExchange(count, stored) __sync_swap(JET2_COUNT(count), (int)(stored))
#define _InterlockedExchangePointer(place, stored) __sync_swap(JET2_PLACE(place), (void *)(stored))
// stored only where `expected` is
#define _InterlockedCompareExchange(count, stored, expected) \
    __sync_val_compare_and_swap(JET2_COUNT(count), (int)(expected), (int)(stored))
#define _InterlockedCompareExchangePointer(place, stored, expected) \
    __sync_val_compare_and_swap(JET2_PLACE(place), (void *)(expected), (void *)(stored))

#define __nop() ((void)0)

// The time stamp counter (game code seeds with it, the host times frames with it). The Vita's platform layer
// provides it; it is left undefined here on purpose, so that the link lists it.
#ifdef __cplusplus
extern "C"
#endif
unsigned long long jet2_rdtsc(void);
#define __rdtsc jet2_rdtsc
