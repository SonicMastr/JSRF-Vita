// Critical sections (spec M2 §4.6), using the Xbox RTL_CRITICAL_SECTION layout and the NT protocol, so guest code
// that looks at the fields sees what it expects:
//   - LockCount starts at -1 (free). Every Enter increments it and every Leave decrements it, so it is the number of
//     unmatched Enters minus 1. That counts the owner's nested Enters as well as other threads waiting;
//   - RecursionCount counts the owner's nested Enters;
//   - OwningThread is the owner's KTHREAD;
//   - the embedded synchronization event wakes one waiter when the owner leaves.
//
// Enter is for PASSIVE_LEVEL only, like the Xbox's: the contended wait is a non-alertable kernel-mode wait, which
// Dispatcher::wait refuses at DISPATCH_LEVEL (src/ke_dispatcher.h).
#if defined(_MSC_VER)
#include <intrin.h>
#endif

#include "kernel_state.h"
#include "xkrnl/functions.h"

namespace xkrnl {
namespace {

// Interlocked +1 / -1 on a guest LONG, returning the new value. Guest code may use LOCK-prefixed instructions on the
// same field, so these must be real atomic read-modify-writes.
LONG atomic_increment(LONG* value) {
#if defined(_MSC_VER)
    return _InterlockedIncrement(reinterpret_cast<volatile long*>(value));
#else
    return __atomic_add_fetch(value, 1, __ATOMIC_SEQ_CST);
#endif
}

LONG atomic_decrement(LONG* value) {
#if defined(_MSC_VER)
    return _InterlockedDecrement(reinterpret_cast<volatile long*>(value));
#else
    return __atomic_sub_fetch(value, 1, __ATOMIC_SEQ_CST);
#endif
}

}  // namespace

void XBOXAPI RtlInitializeCriticalSection(xmem::GuestPtr<RTL_CRITICAL_SECTION> CriticalSection) {
    detail::init_dispatcher_header(CriticalSection->Synchronization, EventSynchronizationObject,
                                   sizeof(KEVENT) / 4, 0);
    CriticalSection->LockCount = -1;
    CriticalSection->RecursionCount = 0;
    CriticalSection->OwningThread = 0;
}

// The critical section's host memory. Like the original, Enter and Leave dereference the pointer without a check; a
// GuestPtr's own -> would map guest address 0 to nullptr, a path GCC then warns the atomics write through.
namespace {
RTL_CRITICAL_SECTION& section(xmem::GuestPtr<RTL_CRITICAL_SECTION> p) {
    return *xmem::host<RTL_CRITICAL_SECTION>(p.address());
}
}  // namespace

void XBOXAPI RtlEnterCriticalSection(xmem::GuestPtr<RTL_CRITICAL_SECTION> CriticalSection) {
    RTL_CRITICAL_SECTION& cs = section(CriticalSection);
    detail::ThreadContext& self = detail::current_thread();
    // The owner is the thread's KTHREAD body, by its guest address (the game can read it).
    HANDLE const me = xmem::guest(self.kthread);
    if (atomic_increment(&cs.LockCount) == 0) {
        // It was -1: free. Take it.
        cs.OwningThread = me;
        cs.RecursionCount = 1;
        return;
    }
    if (cs.OwningThread == me) {
        ++cs.RecursionCount;   // nested Enter by the owner
        return;
    }
    // Held by another thread: wait for the event its Leave sets, then take over.
    DISPATCHER_HEADER* event = &cs.Synchronization;
    detail::state().dispatcher.wait(self, &event, 1, WaitAny, false, kKernelMode, nullptr);
    cs.OwningThread = me;
    cs.RecursionCount = 1;
}

void XBOXAPI RtlLeaveCriticalSection(xmem::GuestPtr<RTL_CRITICAL_SECTION> CriticalSection) {
    RTL_CRITICAL_SECTION& cs = section(CriticalSection);
    if (--cs.RecursionCount > 0) {
        atomic_decrement(&cs.LockCount);   // a nested Leave: still owned
        return;
    }
    cs.OwningThread = 0;
    if (atomic_decrement(&cs.LockCount) >= 0) {
        // Someone is waiting: wake exactly one (a synchronization event resets when it satisfies a wait).
        detail::KernelState& k = detail::state();
        k.dispatcher.set_event(*reinterpret_cast<KEVENT*>(&cs.Synchronization));
        if (k.token) k.token->preempt_point(detail::current_thread_or_null());   // amendment A6
    }
}

}  // namespace xkrnl
