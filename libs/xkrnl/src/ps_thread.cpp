// Guest threads (spec M2 §4.3). Each Xbox thread is a host thread from xplat with its own fake KPCR, TLS area and
// thread object (ThreadContext). It runs SystemRoutine(StartRoutine, StartContext), which for XAPI's CreateThread
// is XAPI's own thread startup at 0x00147EBB, or StartRoutine(StartContext) when there is no SystemRoutine.
#include <xplat/xplat.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include "host_threads.h"
#include "kernel_state.h"
#include "stack_blocks.h"
#include "xkrnl/functions.h"
#include "xkrnl/kpcr.h"
#include "xkrnl/latency.h"
#include "xkrnl/status.h"

namespace xkrnl {
namespace detail {
namespace {

// CreateSuspended (spec M2 §4.3 "Suspend and resume"): wait here until NtResumeThread brings the suspend count to 0.
// Then apply a priority that was set before the thread started; the host can only change the calling thread's
// priority.
void pass_start_gate(ThreadContext& t) {
    KernelState& k = *t.owner;
    k.dispatcher.lock();
    if (k.token) {
        // Spec M4b-D5: a thread created suspended is not ready until NtResumeThread brings its count to 0, so waiting
        // for the token is its start gate too.
        k.token->wait_for_turn_locked(t);
    } else {
        while (t.suspend_count > 0) k.dispatcher.sleep_locked(t);
    }
    t.started = true;
    const bool apply = t.priority_pending;
    const LONG increment = t.base_priority;   // copied under the lock: another thread may change it afterwards
    t.priority_pending = false;
    k.dispatcher.unlock();
    // Spec M18-D5: by the thread's role, through the host's placement policy when there is one (host_threads.h).
    if (apply) set_own_host_priority(role_of_start(t.start_routine), increment);
}

// Runs the thread's routine: SystemRoutine(StartRoutine, StartContext), or StartRoutine(StartContext), through
// call_routine (spec M14-D6; on the guest stack on a stack block, spec M4b-D13). XAPI's SystemRoutine 0x00147EBB never
// returns from here.
void run_start_routine(ThreadContext& t) {
    if (t.system_routine) {
        const uint32_t args[2] = {t.start_routine, t.start_context};
        call_routine(t.system_routine, args, 2);
    } else {
        const uint32_t args[1] = {t.start_context};
        call_routine(t.start_routine, args, 1);
    }
}

void run_start_routine_then_begin_exit(ThreadContext& t) {
    run_start_routine(t);
    t.exit_hands_on_token = begin_thread_exit(t, STATUS_SUCCESS);
}

// Host thread function of every thread PsCreateSystemThreadEx makes.
int guest_thread_main(void* arg) {
    auto* t = static_cast<ThreadContext*>(arg);
    bind_current_thread(*t);
    record_current_stack(t->owner->stack_ranges, t->unique_id);   // spec M4b-D12
    t->owner->host_stacks.record_current(t->unique_id);   // M15-D5 host budget, full-width addresses
    pass_start_gate(*t);
    if (uses_stack_blocks(*t->owner)) {
        // Spec M4b-D13: the stack block is allocated here, after the start gate, while this thread holds the token.
        // The first half of the exit runs on the block too (due DPCs may call guest code); the block is released in
        // the second half, after the thread has left it.
        run_on_thread_stacks(*t, t->stack_bytes, &run_start_routine_then_begin_exit);
        complete_thread_exit(*t, t->exit_hands_on_token);
    } else {
        run_start_routine(*t);
        finish_guest_thread(*t, STATUS_SUCCESS);
    }
    return 0;
}

// PsTerminateSystemThread's last step, on the thread's own OS stack (spec M4b-D13: the stack block is released in
// complete_thread_exit, so the thread must not be standing on it).
[[noreturn]] void exit_off_thread_stacks(ThreadContext& t) {
    complete_thread_exit(t, t.exit_hands_on_token);
    xplat_thread_exit(0);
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

bool begin_thread_exit(ThreadContext& t, NTSTATUS exit_status) {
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
    auto* object = reinterpret_cast<DISPATCHER_HEADER*>(t.kthread);
    object->SignalState = 1;
    k.dispatcher.wake_waiters();
    if (k.token) k.token->signaled_locked(*object);   // spec M4b-D5: ready whoever waits for this thread
    k.threads.forget(&t);
    // Pre-flight P1 (spec M4b-D5): choose the next holder now (due timers and DPCs run on this thread, which is still
    // bound and has its context), but hand the token on only after this thread's memory is freed
    // (complete_thread_exit), so the next holder's first allocations land in the same place on every run.
    const bool hands_on_token = k.token && k.token->participates(t);
    if (hands_on_token) k.token->exit_choose_locked(t);
    k.dispatcher.unlock();
    return hands_on_token;
}

void complete_thread_exit(ThreadContext& t, bool hands_on_token) {
    KernelState& k = *t.owner;
    k.host_stacks.finish(t.unique_id);   // the OS still owns this stack; no dispatcher lock held (M15-D5)
    unbind_current_thread();
    release_thread_stacks(t);   // spec M4b-D13: arena memory, freed before the hand-on like the pool blocks (P1)
    k.threads.destroy(&t);
    if (hands_on_token) {
        k.dispatcher.lock();
        k.token->exit_hand_on_locked();
        k.dispatcher.unlock();
    }
    k.exit.guest_thread_exited();   // last: it may let boot() return and the process end
}

void finish_guest_thread(ThreadContext& t, NTSTATUS exit_status) {
    complete_thread_exit(t, begin_thread_exit(t, exit_status));
}

}  // namespace detail

NTSTATUS XBOXAPI PsCreateSystemThreadEx(xmem::GuestPtr<HANDLE> ThreadHandle, ULONG ThreadExtensionSize,
                                        ULONG KernelStackSize, ULONG TlsDataSize, xmem::GuestPtr<HANDLE> ThreadId,
                                        PKSTART_ROUTINE StartRoutine, PVOID StartContext, BOOLEAN CreateSuspended,
                                        BOOLEAN /*DebuggerThread*/, PKSYSTEM_ROUTINE SystemRoutine) {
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
        const NTSTATUS status = k.ob.insert_handle(t->kthread, ThreadHandle.get());
        if (!nt_success(status)) {
            k.threads.destroy(t);
            return status;
        }
    }
    if (ThreadId) *ThreadId = HANDLE(t->unique_id);
    if (k.token) {
        // Spec M4b-D5: the new thread joins the token before its host thread exists (Ready, or Suspended for
        // CreateSuspended), so the order in which threads are created decides who runs, not the host.
        k.dispatcher.lock();
        k.token->add_locked(*t, CreateSuspended != 0);
        k.dispatcher.unlock();
    }
    const unsigned id = t->unique_id;   // the new thread may be gone before this function returns
    // Logged before the host thread starts, so "created" always comes before the thread's own "exited" line.
    detail::log(LogLevel::Info, "thread %u created: start 0x%08X, system routine 0x%08X%s", id,
                unsigned(StartRoutine), unsigned(SystemRoutine),
                CreateSuspended ? ", suspended" : "");
    k.exit.guest_thread_starting();
    t->stack_bytes = std::max(KernelStackSize, detail::kMinStack);
    // Named by its start routine, so the thread census (spec M18-D1) tells the game thread (0x00147FB4, XAPI's start of
    // the main loop's thread) from CRI's idle counter (0x0013B180), vsync threads (0x0013B1C0, 0x0013B230) and ADX
    // server (0x0013B2A0) (M18 facts §7).
    char name[32];
    std::snprintf(name, sizeof name, "xbox thread 0x%08X", unsigned(StartRoutine));
    // Spec M18-D5: placed by its role (the game thread by its start routine) at its starting increment, when the host
    // gave a placement policy; otherwise as before, at the creator's priority on every CPU.
    xplat_thread* host_thread = detail::create_host_thread(&detail::guest_thread_main, t, detail::host_stack_bytes(*t),
                                                           name, detail::role_of_start(StartRoutine), t->base_priority);
    if (!host_thread) {
        detail::log(LogLevel::Error, "thread %u could not be started (host thread creation failed)", id);
        k.exit.guest_thread_start_failed();
        if (ThreadHandle) k.ob.close(*ThreadHandle);
        if (k.token) {
            k.dispatcher.lock();
            k.token->forget_locked(*t);
            k.dispatcher.unlock();
        }
        k.threads.destroy(t);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    // Detached: the thread object is what tells the guest the thread ended, and the thread may end through
    // xplat_thread_exit, after which joining is not supported.
    xplat_thread_detach(host_thread);
    if (k.token) k.token->preempt_point(detail::current_thread_or_null());   // amendment A6
    return STATUS_SUCCESS;
}

void XBOXAPI PsTerminateSystemThread(NTSTATUS ExitStatus) {
    detail::ThreadContext* t = detail::current_thread_or_null();
    if (!t || t->adopted) {
        std::fprintf(stderr, "xkrnl: PsTerminateSystemThread on a thread the kernel did not start\n");
        std::abort();
    }
    if (detail::on_thread_stacks()) {
        t->exit_hands_on_token = detail::begin_thread_exit(*t, ExitStatus);   // on the block (spec M4b-D13)
        detail::leave_thread_stacks(*t, &detail::exit_off_thread_stacks);
    }
    detail::finish_guest_thread(*t, ExitStatus);
    xplat_thread_exit(0);
}

NTSTATUS XBOXAPI NtResumeThread(HANDLE ThreadHandle, xmem::GuestPtr<ULONG> PreviousSuspendCount) {
    detail::KernelState& k = detail::state();
    void* body = nullptr;
    const NTSTATUS status = k.ob.reference_by_handle(ThreadHandle, k.ob.thread_type.guest, &body);
    if (!nt_success(status)) return status;
    const ULONG previous = detail::with_thread(k, body, [&k](detail::ThreadContext* t) -> ULONG {
        if (!t) return 0;   // the thread has ended
        const ULONG count = t->suspend_count;
        if (count > 0 && --t->suspend_count == 0) {
            // Spec M18-D1, D5: a started thread with a count is asleep in its own NtSuspendThread (suspending another
            // running thread is refused), so this is the wake its return from there measures. Host time, host state.
            if (t->started) t->resume_stamp_ns = xplat_monotonic_ns();
            xplat_cond_signal(t->wake);   // open the start gate
            if (k.token) k.token->resumed_locked(*t);   // spec M4b-D5: ready again
        }
        return count;
    });
    if (PreviousSuspendCount) *PreviousSuspendCount = previous;
    k.ob.dereference(body);
    if (k.token) k.token->preempt_point(detail::current_thread_or_null());   // amendment A6
    return STATUS_SUCCESS;
}

// What this supports (spec M3a-R4):
//  - A thread that has not started yet (CreateSuspended): the count goes up and the start gate holds it.
//  - The calling thread suspending itself: the count goes up, and the thread sleeps on its own condition variable
//    until NtResumeThread brings the count back to 0. CRI's ADX server thread does this at the end of every loop
//    round (0x0013B2A0: ... call SuspendThread([0x27D0E8]) at 0x0013B30D, target 0x00147DAC = NtSuspendThread; the
//    handle at 0x27D0E8 is its own), and the vsync threads wake it with ResumeThread. Without this it would run
//    the loop hot at host IDLE priority. The sleep is the start gate's mechanism (Dispatcher::sleep_locked), which
//    lets go of the dispatcher lock while asleep.
//  - Another thread that is already running: STATUS_NOT_IMPLEMENTED. Win32 SuspendThread stops the target wherever
//    it is, possibly inside the host kernel holding a lock, so a safe version needs an "in kernel" handshake. That
//    is a later milestone's work; CRI's lock hooks (0x0013B0A0 / 0x0013B0E0) suspend the busy "idle counter" thread
//    0x0013B180 this way, and for now it keeps running (see the M3a trap-loop note for the measured effect).
NTSTATUS XBOXAPI NtSuspendThread(HANDLE ThreadHandle, xmem::GuestPtr<ULONG> PreviousSuspendCount) {
    detail::KernelState& k = detail::state();
    void* body = nullptr;
    const NTSTATUS lookup = k.ob.reference_by_handle(ThreadHandle, k.ob.thread_type.guest, &body);
    if (!nt_success(lookup)) return lookup;
    detail::ThreadContext& caller = detail::current_thread();   // a host thread the kernel did not start gets one
    ULONG previous = 0;
    bool unsupported = false;
    k.dispatcher.lock();
    detail::ThreadContext* t = k.threads.find(body);
    if (!t) {
        // The thread has ended: nothing to hold (previous stays 0).
    } else if (t == &caller) {
        // NT would only allow this below DISPATCH_LEVEL, since the thread sleeps (the same rule as any wait).
        if (!detail::wait_allowed_at_irql(t->kpcr[kpcr_off::Irql], nullptr)) {
            std::fprintf(stderr, "xkrnl: a thread suspended itself at DISPATCH_LEVEL or above\n");
            std::abort();
        }
        previous = t->suspend_count++;
        // Sleep until the count is back to 0. Wake-ups can be spurious, so loop on the count, as the start gate does.
        if (k.token) {
            while (t->suspend_count > 0) k.token->suspend_self_locked(*t);   // spec M4b-D5: gives up the token
        } else {
            while (t->suspend_count > 0) k.dispatcher.sleep_locked(*t);
        }
        // Spec M18-D1, D5: CRI's ADX server's wake-to-run latency, from the resume that ended this suspension.
        if (t->resume_stamp_ns != 0) {
            const uint64_t now = xplat_monotonic_ns();
            self_resume_latency().record(now > t->resume_stamp_ns ? now - t->resume_stamp_ns : 0);
            t->resume_stamp_ns = 0;
        }
    } else if (t->started) {
        unsupported = true;
    } else {
        previous = t->suspend_count++;   // still at its start gate: the host can hold it there
        if (k.token) k.token->suspended_before_start_locked(*t);
    }
    k.dispatcher.unlock();
    if (unsupported) {
        detail::warn_once("NtSuspendThread", 0,
                          "cannot suspend another running thread (spec M3a-R4: deferred); "
                          "returning STATUS_NOT_IMPLEMENTED");
    } else if (PreviousSuspendCount) {
        *PreviousSuspendCount = previous;
    }
    k.ob.dereference(body);
    return unsupported ? STATUS_NOT_IMPLEMENTED : STATUS_SUCCESS;
}

LONG XBOXAPI KeSetBasePriorityThread(PVOID Thread, LONG Increment) {
    detail::KernelState& k = detail::state();
    struct Outcome {
        LONG previous = 0;
        bool applies_to_caller = false;
        bool other_running_thread = false;
    };
    const detail::ThreadContext* caller = detail::current_thread_or_null();
    const Outcome outcome = detail::with_thread(k, xmem::host<const void>(Thread), [&](detail::ThreadContext* t) {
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
        detail::set_own_host_priority(detail::role_of_start(caller->start_routine), Increment);
    } else if (outcome.other_running_thread) {
        detail::warn_once("KeSetBasePriorityThread", uint32_t(Increment),
                          "cannot change another running thread's host priority; the value is only stored");
    }
    return outcome.previous;
}

LONG XBOXAPI KeQueryBasePriorityThread(PVOID Thread) {
    return detail::with_thread(detail::state(), xmem::host<const void>(Thread),
                               [](detail::ThreadContext* t) -> LONG { return t ? t->base_priority : 0; });
}

ULONG XBOXAPI KeSetDisableBoostThread(PVOID Thread, ULONG Disable) {
    return detail::with_thread(detail::state(), xmem::host<const void>(Thread), [Disable](detail::ThreadContext* t) -> ULONG {
        if (!t) return 0;
        const ULONG previous = t->disable_boost;
        t->disable_boost = Disable;
        return previous;
    });
}

}  // namespace xkrnl
