// Critical sections, SRW locks and condition variables. The uncontended paths are one atomic operation; contention
// goes through the parking lot (parking.h). Nothing is allocated, so zero-filled structures are valid.
#include <windows.h>

#include "parking.h"
#include "thread_object.h"
#include "trace.h"

namespace {

// Explicitly aligned, so that the atomics stay instructions under -fmax-type-align=1 (windows.h).
typedef uint32_t __attribute__((aligned(4))) Word;
using Pointer = jet2_atomic_pointer;

// ---- critical section: LockCount is 0 free, 1 held, 2 held with a waiter (a futex-style mutex).

constexpr LONG kFree = 0;
constexpr LONG kHeld = 1;
constexpr LONG kContended = 2;

bool compare_exchange(jet2_atomic_long* word, LONG expected, LONG desired) {
    return __atomic_compare_exchange_n(word, &expected, desired, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED);
}

bool still_contended(const void* word) {
    return __atomic_load_n(static_cast<const jet2_atomic_long*>(word), __ATOMIC_RELAXED) == kContended;
}

void lock_word(jet2_atomic_long* word) {
    if (compare_exchange(word, kFree, kHeld)) return;
    while (__atomic_exchange_n(word, kContended, __ATOMIC_ACQUIRE) != kFree)
        jet2::park(word, still_contended, word, jet2::os::kForever);
}

void unlock_word(jet2_atomic_long* word) {
    if (__atomic_exchange_n(word, kFree, __ATOMIC_RELEASE) == kContended) jet2::unpark_one(word);
}

HANDLE owner_of(const CRITICAL_SECTION* section) {
    return __atomic_load_n((const Pointer*)(uintptr_t)&section->OwningThread, __ATOMIC_RELAXED);
}

void set_owner(CRITICAL_SECTION* section, HANDLE owner) {
    __atomic_store_n((Pointer*)(uintptr_t)&section->OwningThread, owner, __ATOMIC_RELAXED);
}

HANDLE self_tag() { return reinterpret_cast<HANDLE>((uintptr_t)jet2::current_thread().id); }

// ---- SRW lock: one word holding the readers' count, a writer bit and a "someone is parked" bit.

constexpr uint32_t kParked = 1u << 31;
constexpr uint32_t kWriter = 1u << 30;
constexpr uint32_t kReaders = kWriter - 1;

Word* srw_word(SRWLOCK* lock) { return reinterpret_cast<Word*>((uintptr_t)&lock->Ptr); }

struct SrwWait {
    const Word* word;
    uint32_t held_mask;  // park only while one of these is set
};

bool srw_busy(const void* context) {
    const SrwWait& wait = *static_cast<const SrwWait*>(context);
    const uint32_t value = __atomic_load_n(wait.word, __ATOMIC_RELAXED);
    return (value & kParked) && (value & wait.held_mask);
}

// Takes the lock by adding `add` when no bit of `held_mask` is set, parking otherwise.
void srw_acquire(Word* word, uint32_t held_mask, uint32_t add) {
    for (;;) {
        uint32_t value = __atomic_load_n(word, __ATOMIC_RELAXED);
        if (!(value & held_mask)) {
            if (__atomic_compare_exchange_n(word, &value, value + add, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
                return;
            continue;
        }
        if (!(value & kParked) &&
            !__atomic_compare_exchange_n(word, &value, value | kParked, false, __ATOMIC_RELAXED, __ATOMIC_RELAXED))
            continue;
        const SrwWait wait{word, held_mask};
        jet2::park(word, srw_busy, &wait, jet2::os::kForever);
    }
}

// ---- condition variable: a generation count; a waiter parks while it is unchanged.

Word* cv_word(CONDITION_VARIABLE* condition) { return reinterpret_cast<Word*>((uintptr_t)&condition->Ptr); }

struct CvWait {
    const Word* word;
    uint32_t generation;
};

bool cv_unchanged(const void* context) {
    const CvWait& wait = *static_cast<const CvWait*>(context);
    return __atomic_load_n(wait.word, __ATOMIC_ACQUIRE) == wait.generation;
}

template <class Unlock, class Lock>
BOOL sleep_on(CONDITION_VARIABLE* condition, DWORD milliseconds, Unlock unlock, Lock lock) {
    Word* word = cv_word(condition);
    const CvWait wait{word, __atomic_load_n(word, __ATOMIC_ACQUIRE)};
    unlock();
    const bool woken = jet2::park(word, cv_unchanged, &wait,
                                  milliseconds == INFINITE ? jet2::os::kForever : (uint64_t)milliseconds * 1000);
    lock();
    if (!woken) SetLastError(ERROR_TIMEOUT);
    return woken ? TRUE : FALSE;
}

void wake(CONDITION_VARIABLE* condition, bool all) {
    __atomic_add_fetch(cv_word(condition), 1, __ATOMIC_RELEASE);
    if (all)
        jet2::unpark_all(cv_word(condition));
    else
        jet2::unpark_one(cv_word(condition));
}

}  // namespace

extern "C" {

void InitializeCriticalSection(CRITICAL_SECTION* section) { memset(section, 0, sizeof *section); }

BOOL InitializeCriticalSectionAndSpinCount(CRITICAL_SECTION* section, DWORD) {
    InitializeCriticalSection(section);
    return TRUE;
}

void EnterCriticalSection(CRITICAL_SECTION* section) {
    const HANDLE self = self_tag();
    if (owner_of(section) == self) {
        ++section->RecursionCount;
        return;
    }
    if (TryEnterCriticalSection(section)) return;
    jet2::trace_call("EnterCriticalSection (held by another)", __builtin_return_address(0));
    lock_word(&section->LockCount);
    set_owner(section, self);
    section->RecursionCount = 1;
}

BOOL TryEnterCriticalSection(CRITICAL_SECTION* section) {
    const HANDLE self = self_tag();
    if (owner_of(section) == self) {
        ++section->RecursionCount;
        return TRUE;
    }
    if (!compare_exchange(&section->LockCount, kFree, kHeld)) return FALSE;
    set_owner(section, self);
    section->RecursionCount = 1;
    return TRUE;
}

void LeaveCriticalSection(CRITICAL_SECTION* section) {
    if (--section->RecursionCount > 0) return;
    set_owner(section, nullptr);
    unlock_word(&section->LockCount);
}

void DeleteCriticalSection(CRITICAL_SECTION* section) { memset(section, 0, sizeof *section); }

void InitializeSRWLock(SRWLOCK* lock) { lock->Ptr = nullptr; }

void AcquireSRWLockExclusive(SRWLOCK* lock) { srw_acquire(srw_word(lock), kWriter | kReaders, kWriter); }

BOOLEAN TryAcquireSRWLockExclusive(SRWLOCK* lock) {
    Word* word = srw_word(lock);
    uint32_t value = __atomic_load_n(word, __ATOMIC_RELAXED);
    while (!(value & (kWriter | kReaders)))
        if (__atomic_compare_exchange_n(word, &value, value | kWriter, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
            return TRUE;
    return FALSE;
}

void ReleaseSRWLockExclusive(SRWLOCK* lock) {
    Word* word = srw_word(lock);
    if (__atomic_exchange_n(word, 0, __ATOMIC_RELEASE) & kParked) jet2::unpark_all(word);
}

void AcquireSRWLockShared(SRWLOCK* lock) { srw_acquire(srw_word(lock), kWriter, 1); }

void ReleaseSRWLockShared(SRWLOCK* lock) {
    Word* word = srw_word(lock);
    const uint32_t before = __atomic_fetch_sub(word, 1, __ATOMIC_RELEASE);
    if ((before & kReaders) == 1 && (before & kParked)) {
        __atomic_fetch_and(word, ~kParked, __ATOMIC_RELAXED);
        jet2::unpark_all(word);
    }
}

void InitializeConditionVariable(CONDITION_VARIABLE* condition) { condition->Ptr = nullptr; }

BOOL SleepConditionVariableSRW(CONDITION_VARIABLE* condition, SRWLOCK* lock, DWORD milliseconds, ULONG flags) {
    const bool shared = (flags & CONDITION_VARIABLE_LOCKMODE_SHARED) != 0;
    return sleep_on(
        condition, milliseconds, [=] { shared ? ReleaseSRWLockShared(lock) : ReleaseSRWLockExclusive(lock); },
        [=] { shared ? AcquireSRWLockShared(lock) : AcquireSRWLockExclusive(lock); });
}

BOOL SleepConditionVariableCS(CONDITION_VARIABLE* condition, CRITICAL_SECTION* section, DWORD milliseconds) {
    return sleep_on(
        condition, milliseconds, [=] { LeaveCriticalSection(section); }, [=] { EnterCriticalSection(section); });
}

void WakeConditionVariable(CONDITION_VARIABLE* condition) { wake(condition, false); }
void WakeAllConditionVariable(CONDITION_VARIABLE* condition) { wake(condition, true); }

DWORD GetCurrentThreadId(void) { return jet2::current_thread().id; }

}  // extern "C"
