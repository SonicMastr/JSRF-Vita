// The interlocked operations, on the compiler's atomics (full barriers, as on Windows), and the test of an overlapped
// transfer.
//
// The port compiles with -fmax-type-align=1, under which clang makes an atomic through a plain pointer a libatomic
// call (and there is no libatomic). A pointer to an explicitly aligned type keeps it an instruction; the cast goes
// through an integer, or clang keeps the lower alignment of a struct member's address.
#pragma once

#include "structures.h"

typedef LONG __attribute__((aligned(4))) jet2_atomic_long;
typedef LONG64 __attribute__((aligned(8))) jet2_atomic_long64;
typedef ULONG_PTR __attribute__((aligned(__SIZEOF_POINTER__))) jet2_atomic_ulong_ptr;
typedef void* __attribute__((aligned(__SIZEOF_POINTER__))) jet2_atomic_pointer;
#define JET2_LONG(p) ((volatile jet2_atomic_long*)(uintptr_t)(p))
#define JET2_LONG64(p) ((volatile jet2_atomic_long64*)(uintptr_t)(p))

static inline LONG InterlockedIncrement(volatile LONG* p) {
    return __atomic_add_fetch(JET2_LONG(p), 1, __ATOMIC_SEQ_CST);
}
static inline LONG InterlockedDecrement(volatile LONG* p) {
    return __atomic_sub_fetch(JET2_LONG(p), 1, __ATOMIC_SEQ_CST);
}
static inline LONG InterlockedExchange(volatile LONG* p, LONG v) {
    return __atomic_exchange_n(JET2_LONG(p), v, __ATOMIC_SEQ_CST);
}
static inline LONG InterlockedExchangeAdd(volatile LONG* p, LONG v) {
    return __atomic_fetch_add(JET2_LONG(p), v, __ATOMIC_SEQ_CST);
}
static inline LONG InterlockedCompareExchange(volatile LONG* p, LONG v, LONG compare) {
    __atomic_compare_exchange_n(JET2_LONG(p), &compare, v, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    return compare;
}
static inline LONG64 InterlockedIncrement64(volatile LONG64* p) {
    return __atomic_add_fetch(JET2_LONG64(p), 1, __ATOMIC_SEQ_CST);
}
static inline LONG64 InterlockedExchangeAdd64(volatile LONG64* p, LONG64 v) {
    return __atomic_fetch_add(JET2_LONG64(p), v, __ATOMIC_SEQ_CST);
}

// Acquire: the I/O worker stores Internal after the data it read (overlapped.cpp).
#define HasOverlappedIoCompleted(o) \
    (__atomic_load_n((const jet2_atomic_ulong_ptr*)(uintptr_t)&(o)->Internal, __ATOMIC_ACQUIRE) != STATUS_PENDING)
