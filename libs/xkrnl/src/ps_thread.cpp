// Guest threads (spec M2 §4.3). Each Xbox thread is a host thread from xplat with its own fake KPCR, TLS area and
// thread object (ThreadContext). It runs SystemRoutine(StartRoutine, StartContext), which for XAPI's CreateThread
// is XAPI's own thread startup at 0x00147EBB, or StartRoutine(StartContext) when there is no SystemRoutine.
#include <xplat/xplat.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include "kernel_state.h"
#include "xkrnl/functions.h"
#include "xkrnl/kpcr.h"
#include "xkrnl/status.h"

namespace xkrnl {
namespace detail {
namespace {

// Xbox base-priority increments (XDK THREAD_PRIORITY_*: IDLE -15, LOWEST -2, BELOW_NORMAL -1, NORMAL 0,
// ABOVE_NORMAL 1, HIGHEST 2, TIME_CRITICAL 15) mapped onto the host's four levels.
xplat_priority host_priority(LONG increment) {
    if (increment >= 15) return XPLAT_PRIORITY_TIME_CRITICAL;
    if (increment >= 2) return XPLAT_PRIORITY_HIGH;
    if (increment <= -2) return XPLAT_PRIORITY_LOW;
    return XPLAT_PRIORITY_NORMAL;
}

// CreateSuspended (spec M2 §4.3 "Suspend and resume"): wait here until NtResumeThread brings the suspend count to 0. Then apply a priority
// that was set before the thread started; the host can only change the calling thread's priority.
void pass_start_gate(ThreadContext& t) {
    KernelState& k = *t.owner;
    k.dispatcher.lock();
    while (t.suspend_count > 0) k.dispatcher.sleep_locked(t);
    t.started = true;
    const bool apply = t.priority_pending;
    const LONG increment = t.base_priority;   // copied under the lock: another thread may change it afterwards
    t.priority_pending = false;
    k.dispatcher.unlock();
    if (apply) xplat_thread_set_priority(host_priority(increment));
}

// Host thread function of every thread PsCreateSystemThreadEx makes.
int guest_thread_main(void* arg) {
    auto* t = static_cast<ThreadContext*>(arg);
    bind_current_thread(*t);
    pass_start_gate(*t);
    if (t->system_routine) {
        t->system_routine(t->start_routine, t->start_context);   // XAPI's 0x00147EBB never returns from here
    } else {
        t->start_routine(t->start_context);
    }
    finish_guest_thread(*t, STATUS_SUCCESS);
    return 0;
}

// Looks up the context behind a thread object body and runs `use(context)` with it, or `use(nullptr)` once the
// thread has ended. The dispatcher lock is held for the call, which is what keeps the context alive: a thread
// removes itself from the lookup under that lock before its context is freed (finish_guest_thread).
template <typename Use>
auto with_thread(KernelState& k, const void* kthread, Use use) {
    k.dispatcher.lock();
    ThreadContext* t = k.threads.find(kthread);
    auto result = use(t);
    k.dispatcher.unlock();
    return result;
}

}  // namespace

void finish_guest_thread(ThreadContext& t, NTSTATUS exit_status) {
    KernelState& k = *t.owner;
    log(LogLevel::Info, "thread %u exited with status 0x%08X", t.unique_id, unsigned(exit_status));
    // A thread that ends while raised would keep the dispatch lock for good and hang every thread that later raises
    // to DISPATCH_LEVEL. NT would bugcheck here (the real kernel cannot recover); the host repairs it and says so.
    const KIRQL leftover = t.kpcr[kpcr_off::Irql];
    if (leftover != PASSIVE_LEVEL) {
        log(LogLevel::Error, "thread %u exited at IRQL %u", t.unique_id, unsigned(leftover));
        lower_irql(t, PASSIVE_LEVEL);
    }
    // Signal the thread object and take the thread out of the lookup in one critical section, so a thread that
    // sees the object signaled can no longer find (and use) the context that is about to be freed.
    k.dispatcher.lock();
    reinterpret_cast<DISPATCHER_HEADER*>(t.kthread)->SignalState = 1;
    k.dispatcher.wake_waiters();
    k.threads.forget(&t);
    k.dispatcher.unlock();
    unbind_current_thread();
    k.threads.destroy(&t);
    k.exit.guest_thread_exited();   // last: it may let boot() return and the process end
}

}  // namespace detail

NTSTATUS XBOXAPI PsCreateSystemThreadEx(HANDLE* ThreadHandle, ULONG ThreadExtensionSize, ULONG KernelStackSize,
                                        ULONG TlsDataSize, HANDLE* ThreadId, PKSTART_ROUTINE StartRoutine,
                                        PVOID StartContext, BOOLEAN CreateSuspended, BOOLEAN /*DebuggerThread*/,
                                        PKSYSTEM_ROUTINE SystemRoutine) {
    detail::KernelState& k = detail::state();
    if (ThreadExtensionSize != 0) {
        // Debugger-only data after the ETHREAD; nothing in a retail game reads it.
        detail::warn_once("PsCreateSystemThreadEx", ThreadExtensionSize, "ThreadExtensionSize is ignored");
    }
    detail::ThreadContext* t = k.threads.create(TlsDataSize);
    if (!t) return STATUS_INSUFFICIENT_RESOURCES;
    t->start_routine = StartRoutine;
    t->start_context = StartContext;
    t->system_routine = SystemRoutine;
    t->suspend_count = CreateSuspended ? 1 : 0;
    if (ThreadHandle) {
        const NTSTATUS status = k.ob.insert_handle(t->kthread, ThreadHandle);
        if (!nt_success(status)) {
            k.threads.destroy(t);
            return status;
        }
    }
    if (ThreadId) *ThreadId = reinterpret_cast<HANDLE>(uintptr_t(t->unique_id));
    const unsigned id = t->unique_id;   // the new thread may be gone before this function returns
    // Logged before the host thread starts, so "created" always comes before the thread's own "exited" line.
    detail::log(LogLevel::Info, "thread %u created: start 0x%08X, system routine 0x%08X%s", id,
                unsigned(reinterpret_cast<uintptr_t>(StartRoutine)), unsigned(reinterpret_cast<uintptr_t>(SystemRoutine)),
                CreateSuspended ? ", suspended" : "");
    k.exit.guest_thread_starting();
    xplat_thread* host_thread = xplat_thread_create(&detail::guest_thread_main, t,
                                                    std::max(KernelStackSize, detail::kMinStack), "xbox thread");
    if (!host_thread) {
        detail::log(LogLevel::Error, "thread %u could not be started (host thread creation failed)", id);
        k.exit.guest_thread_start_failed();
        if (ThreadHandle) k.ob.close(*ThreadHandle);
        k.threads.destroy(t);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    // Detached: the thread object is what tells the guest the thread ended, and the thread may end through
    // xplat_thread_exit, after which joining is not supported.
    xplat_thread_detach(host_thread);
    return STATUS_SUCCESS;
}

void XBOXAPI PsTerminateSystemThread(NTSTATUS ExitStatus) {
    detail::ThreadContext* t = detail::current_thread_or_null();
    if (!t || t->adopted) {
        std::fprintf(stderr, "xkrnl: PsTerminateSystemThread on a thread the kernel did not start\n");
        std::abort();
    }
    detail::finish_guest_thread(*t, ExitStatus);
    xplat_thread_exit(0);
}

NTSTATUS XBOXAPI NtResumeThread(HANDLE ThreadHandle, ULONG* PreviousSuspendCount) {
    detail::KernelState& k = detail::state();
    void* body = nullptr;
    const NTSTATUS status = k.ob.reference_by_handle(ThreadHandle, k.ob.thread_type.guest, &body);
    if (!nt_success(status)) return status;
    const ULONG previous = detail::with_thread(k, body, [](detail::ThreadContext* t) -> ULONG {
        if (!t) return 0;   // the thread has ended
        const ULONG count = t->suspend_count;
        if (count > 0 && --t->suspend_count == 0) xplat_cond_signal(t->wake);   // open the start gate
        return count;
    });
    if (PreviousSuspendCount) *PreviousSuspendCount = previous;
    k.ob.dereference(body);
    return STATUS_SUCCESS;
}

NTSTATUS XBOXAPI NtSuspendThread(HANDLE ThreadHandle, ULONG* PreviousSuspendCount) {
    detail::KernelState& k = detail::state();
    void* body = nullptr;
    const NTSTATUS lookup = k.ob.reference_by_handle(ThreadHandle, k.ob.thread_type.guest, &body);
    if (!nt_success(lookup)) return lookup;
    ULONG previous = 0;
    const NTSTATUS status = detail::with_thread(k, body, [&previous](detail::ThreadContext* t) -> NTSTATUS {
        if (!t) return STATUS_SUCCESS;   // the thread has ended: nothing to hold (previous stays 0)
        // Only a thread still at its start gate can be held (spec M2 §4.3, M2-D7): the host cannot stop a running thread.
        if (t->started) return STATUS_NOT_IMPLEMENTED;
        previous = t->suspend_count++;
        return STATUS_SUCCESS;
    });
    if (status == STATUS_SUCCESS) {
        if (PreviousSuspendCount) *PreviousSuspendCount = previous;
    } else {
        detail::warn_once("NtSuspendThread", 0,
                          "cannot suspend a running thread (spec M2 §4.3); returning STATUS_NOT_IMPLEMENTED");
    }
    k.ob.dereference(body);
    return status;
}

LONG XBOXAPI KeSetBasePriorityThread(PVOID Thread, LONG Increment) {
    detail::KernelState& k = detail::state();
    struct Outcome {
        LONG previous = 0;
        bool applies_to_caller = false;
        bool other_running_thread = false;
    };
    const detail::ThreadContext* caller = detail::current_thread_or_null();
    const Outcome outcome = detail::with_thread(k, Thread, [&](detail::ThreadContext* t) {
        Outcome o;
        if (!t) return o;   // the thread has ended
        o.previous = t->base_priority;
        t->base_priority = Increment;
        o.applies_to_caller = t == caller;
        o.other_running_thread = !o.applies_to_caller && t->started;
        if (!o.applies_to_caller && !t->started) t->priority_pending = true;   // applied at the start gate
        return o;
    });
    if (outcome.applies_to_caller) {
        xplat_thread_set_priority(detail::host_priority(Increment));
    } else if (outcome.other_running_thread) {
        detail::warn_once("KeSetBasePriorityThread", uint32_t(Increment),
                          "cannot change another running thread's host priority; the value is only stored");
    }
    return outcome.previous;
}

LONG XBOXAPI KeQueryBasePriorityThread(PVOID Thread) {
    return detail::with_thread(detail::state(), Thread,
                               [](detail::ThreadContext* t) -> LONG { return t ? t->base_priority : 0; });
}

ULONG XBOXAPI KeSetDisableBoostThread(PVOID Thread, ULONG Disable) {
    return detail::with_thread(detail::state(), Thread, [Disable](detail::ThreadContext* t) -> ULONG {
        if (!t) return 0;
        const ULONG previous = t->disable_boost;
        t->disable_boost = Disable;
        return previous;
    });
}

}  // namespace xkrnl
