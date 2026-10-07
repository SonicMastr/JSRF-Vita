#include "ke_dispatcher.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <optional>

#include "kernel_state.h"
#include "run_token.h"
#include "time_util.h"
#include "xkrnl/functions.h"
#include "xkrnl/status.h"

namespace xkrnl {
namespace detail {
namespace {

// Whether the calling thread holds the dispatcher lock (for the lock rules in ke_dispatcher.h).
thread_local bool t_holds_dispatcher_lock = false;

// When a wait with this timeout gives up, in xplat_monotonic_ns() time; nullopt waits forever.
std::optional<uint64_t> deadline_for(const LARGE_INTEGER* timeout) {
    if (!timeout) return std::nullopt;
    const uint64_t now = xplat_monotonic_ns();
    const uint64_t ticks = ticks_from_now_100ns(timeout->QuadPart);   // how long to wait, in 100 ns
    if (ticks == 0) return now;   // a poll, or an absolute time that has passed
    // More than fits in 64 bits of nanoseconds (about 584 years) is as good as forever; converting it would wrap.
    if (ticks > (UINT64_MAX - now) / 100) return std::nullopt;
    return now + ticks * 100;
}

// A satisfied wait consumes synchronization objects: they go back to non-signaled.
void consume(DISPATCHER_HEADER& h) {
    if (h.Type == EventSynchronizationObject || h.Type == TimerSynchronizationObject) h.SignalState = 0;
}

// The wait's objects are signaled: consume them and give the status (spec M2 §4.2); nullopt while they are not.
// WaitAny takes the first signaled object; WaitAll needs all of them at once. A plain delay (count 0) never is.
std::optional<NTSTATUS> satisfy_locked(DISPATCHER_HEADER* const* objects, uint32_t count, WAIT_TYPE type) {
    if (count > 0 && type == WaitAny) {
        for (uint32_t i = 0; i < count; ++i) {
            if (objects[i]->SignalState > 0) {
                consume(*objects[i]);
                return STATUS_WAIT_0 + NTSTATUS(i);
            }
        }
    } else if (count > 0) {
        const bool all = std::all_of(objects, objects + count, [](const DISPATCHER_HEADER* h) {
            return h->SignalState > 0;
        });
        if (all) {
            for (uint32_t i = 0; i < count; ++i) consume(*objects[i]);
            return STATUS_WAIT_0;
        }
    }
    return std::nullopt;
}

// A wait's deadline in virtual time (deterministic mode): like deadline_for, against the virtual clock and the
// deterministic system time for absolute timeouts.
std::optional<uint64_t> virtual_deadline_ns(const KernelState& k, const LARGE_INTEGER* timeout) {
    if (!timeout) return std::nullopt;
    const uint64_t now = k.clock->now_ns();
    const uint64_t ticks = ticks_from_now_100ns(k, timeout->QuadPart);
    if (ticks == 0) return now;
    if (ticks > (UINT64_MAX - now) / 100) return std::nullopt;   // as good as forever (XAPI's INFINITE sleep)
    return now + ticks * 100;
}

// A user APC routine: XAPI passes NtUserIoApcDispatcher (a host function, reached through its thunk slot) or its own
// routine. call_routine runs either (spec M14-D6); on a stack block (spec M4b-D13) call_guest decides by address
// which stack it runs on.
void run_user_apc(const UserApc& apc) {
    const uint32_t args[3] = {apc.context, apc.iosb.address(), 0};
    call_routine(apc.routine, args, 3);
}

// What a wait on a file waits on: a notification event that is always signaled. It is host memory the guest never
// sees, so its wait list is not linked to itself (the links would be guest addresses, spec M14-D2).
DISPATCHER_HEADER& always_signaled() {
    static DISPATCHER_HEADER header = [] {
        DISPATCHER_HEADER h{};
        h.Type = EventNotificationObject;
        h.Size = sizeof(KEVENT) / 4;
        h.SignalState = 1;
        return h;
    }();
    return header;
}

}  // namespace

void init_dispatcher_header(DISPATCHER_HEADER& header, UCHAR type, UCHAR size_in_dwords, LONG signal_state) {
    header.Type = type;
    header.Absolute = 0;
    header.Size = size_in_dwords;
    header.Inserted = 0;
    header.SignalState = signal_state;
    header.WaitListHead.Flink = xmem::GuestPtr<LIST_ENTRY>::from(&header.WaitListHead);
    header.WaitListHead.Blink = header.WaitListHead.Flink;
}

bool is_waitable(const DISPATCHER_HEADER& header) {
    switch (header.Type) {
        case EventNotificationObject:
        case EventSynchronizationObject:
        case ThreadObject:
        case TimerNotificationObject:
        case TimerSynchronizationObject: return true;
        default: return false;
    }
}

DISPATCHER_HEADER* waitable_header(KernelState& k, void* body) {
    const ObjectType* type = k.ob.type_of(body);
    if (type == &k.ob.file_type) return &always_signaled();
    if (type == &k.ob.event_type || type == &k.ob.thread_type) return static_cast<DISPATCHER_HEADER*>(body);
    return nullptr;
}

bool wait_allowed_at_irql(KIRQL irql, const LARGE_INTEGER* timeout) {
    const bool is_poll = timeout && timeout->QuadPart == 0;
    return irql < DISPATCH_LEVEL || is_poll;
}

Dispatcher::Dispatcher() : lock_(xplat_mutex_create()) {
    if (!lock_) {
        std::fprintf(stderr, "xkrnl: cannot create the dispatcher lock\n");
        std::abort();
    }
}

Dispatcher::~Dispatcher() {
    xplat_mutex_destroy(lock_);
}

void Dispatcher::lock() {
    if (t_holds_dispatcher_lock) {
        std::fprintf(stderr, "xkrnl: the dispatcher lock was taken recursively\n");
        std::abort();
    }
    xplat_mutex_lock(lock_);
    t_holds_dispatcher_lock = true;
}

void Dispatcher::unlock() {
    t_holds_dispatcher_lock = false;
    xplat_mutex_unlock(lock_);
}

bool Dispatcher::held_by_current_thread() const {
    return t_holds_dispatcher_lock;
}

void Dispatcher::wake_waiters() {
    for (ThreadContext* t : waiters_) xplat_cond_signal(t->wake);
}

void Dispatcher::sleep_locked(ThreadContext& self, std::optional<uint64_t> timeout_ns) {
    waiters_.push_back(&self);
    t_holds_dispatcher_lock = false;   // released while asleep
    if (timeout_ns) {
        xplat_cond_wait_timeout_ns(self.wake, lock_, *timeout_ns);
    } else {
        xplat_cond_wait(self.wake, lock_);
    }
    t_holds_dispatcher_lock = true;
    waiters_.erase(std::find(waiters_.begin(), waiters_.end(), &self));
}

NTSTATUS Dispatcher::wait(ThreadContext& self, DISPATCHER_HEADER* const* objects, uint32_t count, WAIT_TYPE type,
                          bool alertable, KPROCESSOR_MODE wait_mode, const LARGE_INTEGER* timeout) {
    if (!wait_allowed_at_irql(self.kpcr[kpcr_off::Irql], timeout)) {
        std::fprintf(stderr, "xkrnl: a wait that can block was started at DISPATCH_LEVEL or above\n");
        std::abort();
    }
    if (token_ && token_->participates(self))
        return wait_with_token(self, objects, count, type, alertable, wait_mode, timeout);
    const bool deliver_apcs = alertable && wait_mode == kUserMode;
    const std::optional<uint64_t> deadline = deadline_for(timeout);
    lock();
    for (;;) {
        if (const std::optional<NTSTATUS> satisfied = satisfy_locked(objects, count, type)) {
            unlock();
            return *satisfied;
        }
        if (deliver_apcs && !self.apcs.empty()) {
            std::vector<UserApc> apcs;
            apcs.swap(self.apcs);
            unlock();
            for (const UserApc& apc : apcs) run_user_apc(apc);   // guest code: never under the lock
            return STATUS_USER_APC;
        }
        const uint64_t now = xplat_monotonic_ns();
        if (deadline && now >= *deadline) {
            unlock();
            return STATUS_TIMEOUT;
        }
        // Sleep until a signal (or the deadline), then check everything again: wake-ups can be spurious, and
        // another waiter may have consumed the object first.
        sleep_locked(self, deadline ? std::optional<uint64_t>(*deadline - now) : std::nullopt);
    }
}

// A guest thread of a deterministic run (spec M4b-D5, §4.2). The same checks as wait(), but its deadline is in
// virtual time, and instead of sleeping it hands the run token on (RunToken::block_locked), which may move the clock to
// the earliest deadline. It checks everything again once it holds the token.
NTSTATUS Dispatcher::wait_with_token(ThreadContext& self, DISPATCHER_HEADER* const* objects, uint32_t count,
                                     WAIT_TYPE type, bool alertable, KPROCESSOR_MODE wait_mode,
                                     const LARGE_INTEGER* timeout) {
    KernelState& k = state();
    const bool deliver_apcs = alertable && wait_mode == kUserMode;
    const std::optional<uint64_t> deadline = virtual_deadline_ns(k, timeout);
    // Pre-flight P5: at DISPATCH_LEVEL or above a zero-length delay is a poll (the thread holds the dispatch lock).
    const bool zero_delay = count == 0 && timeout && timeout->QuadPart == 0 && self.kpcr[kpcr_off::Irql] < DISPATCH_LEVEL;
    lock();
    for (;;) {
        if (const std::optional<NTSTATUS> satisfied = satisfy_locked(objects, count, type)) {
            unlock();
            return *satisfied;
        }
        if (deliver_apcs && !self.apcs.empty()) {
            std::vector<UserApc> apcs;
            apcs.swap(self.apcs);
            unlock();
            for (const UserApc& apc : apcs) run_user_apc(apc);   // guest code: never under the lock
            return STATUS_USER_APC;
        }
        if (zero_delay) {
            // Amendment A13: NT's zero-length delay (XAPI's Sleep(0)) gives the CPU to a ready thread of equal or higher
            // priority. Without this, a guest loop that polls with Sleep(0) would keep the token. Due timers and DPCs
            // run first (pre-flight P5), so a poll that waits for a DPC's effect sees it.
            unlock();
            k.timers.service(self, interrupt_time_100ns(k));
            lock();
            token_->yield_locked(self);
            unlock();
            return STATUS_TIMEOUT;
        }
        if (deadline && k.clock->now_ns() >= *deadline) {
            unlock();
            return STATUS_TIMEOUT;
        }
        token_->block_locked(self, BlockedWait{objects, count, deliver_apcs, deadline});
    }
}

void Dispatcher::park_locked(ThreadContext& self) {
    t_holds_dispatcher_lock = false;   // released while asleep
    xplat_cond_wait(self.wake, lock_);
    t_holds_dispatcher_lock = true;
}

void Dispatcher::queue_user_apc(ThreadContext& thread, const UserApc& apc) {
    lock();
    thread.apcs.push_back(apc);
    xplat_cond_signal(thread.wake);
    if (token_) token_->apc_queued_locked(thread);
    unlock();
}

LONG Dispatcher::set_event(KEVENT& event) {
    lock();
    const LONG previous = event.Header.SignalState;
    event.Header.SignalState = 1;
    wake_waiters();
    if (token_) token_->signaled_locked(event.Header);   // spec M4b-D5: ready the guest threads that wait on it
    unlock();
    return previous;
}

LONG Dispatcher::reset_event(KEVENT& event) {
    lock();
    const LONG previous = event.Header.SignalState;
    event.Header.SignalState = 0;
    unlock();
    return previous;
}

void Dispatcher::signal(DISPATCHER_HEADER& header) {
    lock();
    header.SignalState = 1;
    wake_waiters();
    if (token_) token_->signaled_locked(header);
    unlock();
}

}  // namespace detail

LONG XBOXAPI KeSetEvent(xmem::GuestPtr<KEVENT> Event, LONG /*Increment*/, BOOLEAN /*Wait*/) {
    // Increment is a priority boost and Wait an optimization hint for the caller's next wait; neither changes what
    // the event does.
    detail::KernelState& k = detail::state();
    const LONG previous = k.dispatcher.set_event(*Event);
    if (k.token) k.token->preempt_point(detail::current_thread_or_null());   // amendment A6
    return previous;
}

namespace detail {
NTSTATUS set_event_by_handle(KernelState& k, HANDLE EventHandle, LONG* PreviousState) {
    void* body = nullptr;
    const NTSTATUS status = k.ob.reference_by_handle(EventHandle, k.ob.event_type.guest, &body);
    if (!nt_success(status)) return status;
    const LONG previous = k.dispatcher.set_event(*static_cast<KEVENT*>(body));
    if (PreviousState) *PreviousState = previous;
    k.ob.dereference(body);
    return STATUS_SUCCESS;
}
}  // namespace detail

NTSTATUS XBOXAPI NtCreateEvent(xmem::GuestPtr<HANDLE> EventHandle, xmem::GuestPtr<OBJECT_ATTRIBUTES> ObjectAttributes,
                               ULONG EventType, BOOLEAN InitialState) {
    *EventHandle = 0;
    if (ObjectAttributes && ObjectAttributes->ObjectName) {
        detail::warn_once("NtCreateEvent", 0,
                          "named events are not supported (spec M2 §4.5); returning STATUS_NOT_IMPLEMENTED");
        return STATUS_NOT_IMPLEMENTED;
    }
    if (EventType != NotificationEvent && EventType != SynchronizationEvent) return STATUS_INVALID_PARAMETER;
    detail::KernelState& k = detail::state();
    auto* event = static_cast<KEVENT*>(k.ob.create(k.ob.event_type, sizeof(KEVENT)));
    if (!event) return STATUS_INSUFFICIENT_RESOURCES;
    detail::init_dispatcher_header(event->Header, UCHAR(EventType), sizeof(KEVENT) / 4, InitialState ? 1 : 0);
    const NTSTATUS status = k.ob.insert_handle(event, EventHandle.get());
    k.ob.dereference(event);   // from now on the handle holds the only reference
    return status;
}

NTSTATUS XBOXAPI NtSetEvent(HANDLE EventHandle, xmem::GuestPtr<LONG> PreviousState) {
    detail::KernelState& k = detail::state();
    const NTSTATUS status = detail::set_event_by_handle(k, EventHandle, PreviousState.get());
    if (k.token) k.token->preempt_point(detail::current_thread_or_null());   // amendment A6
    return status;
}

NTSTATUS XBOXAPI NtClearEvent(HANDLE EventHandle) {
    detail::KernelState& k = detail::state();
    void* body = nullptr;
    const NTSTATUS status = k.ob.reference_by_handle(EventHandle, k.ob.event_type.guest, &body);
    if (!nt_success(status)) return status;
    k.dispatcher.reset_event(*static_cast<KEVENT*>(body));
    k.ob.dereference(body);
    return STATUS_SUCCESS;
}

NTSTATUS XBOXAPI KeWaitForSingleObject(PVOID Object, ULONG /*WaitReason*/, KPROCESSOR_MODE WaitMode,
                                       BOOLEAN Alertable, xmem::GuestPtr<LARGE_INTEGER> Timeout) {
    auto* header = xmem::host<DISPATCHER_HEADER>(Object);
    if (!detail::is_waitable(*header)) {
        detail::warn_once("KeWaitForSingleObject", header->Type,
                          "cannot wait on this dispatcher object type; returning STATUS_NOT_IMPLEMENTED");
        return STATUS_NOT_IMPLEMENTED;
    }
    return detail::state().dispatcher.wait(detail::current_thread(), &header, 1, WaitAny, Alertable != 0, WaitMode,
                                        Timeout.get());
}

namespace {

// NtWaitForMultipleObjectsEx's work on host pointers (NtWaitForSingleObject[Ex] pass their one handle).
NTSTATUS wait_for_handles(ULONG Count, const HANDLE* Handles, ULONG WaitType, KPROCESSOR_MODE WaitMode,
                          BOOLEAN Alertable, const LARGE_INTEGER* Timeout) {
    if (Count == 0 || Count > kMaximumWaitObjects || (WaitType != WaitAll && WaitType != WaitAny))
        return STATUS_INVALID_PARAMETER;
    detail::KernelState& k = detail::state();
    void* bodies[kMaximumWaitObjects] = {};
    DISPATCHER_HEADER* headers[kMaximumWaitObjects] = {};
    NTSTATUS status = STATUS_SUCCESS;
    ULONG referenced = 0;
    // Hold a reference to every object for the whole wait, so none can be destroyed under it.
    for (; referenced < Count; ++referenced) {
        status = k.ob.reference_by_handle(Handles[referenced], nullptr, &bodies[referenced]);
        if (!nt_success(status)) break;
        headers[referenced] = detail::waitable_header(k, bodies[referenced]);
        if (!headers[referenced]) {
            // One warning per object type (its pool tag), so each unsupported type shows up in the log.
            const OBJECT_TYPE* type = detail::ObjectManager::header_of(bodies[referenced])->Type.get();
            const ULONG type_tag = type ? type->PoolTag : 0;
            k.ob.dereference(bodies[referenced]);
            detail::warn_once("NtWaitForMultipleObjectsEx", type_tag,
                              "cannot wait on this object type; returning STATUS_NOT_IMPLEMENTED");
            status = STATUS_NOT_IMPLEMENTED;
            break;
        }
    }
    if (nt_success(status)) {
        status = k.dispatcher.wait(detail::current_thread(), headers, Count, WAIT_TYPE(WaitType), Alertable != 0,
                                   WaitMode, Timeout);
    }
    for (ULONG i = 0; i < referenced; ++i) k.ob.dereference(bodies[i]);
    return status;
}

}  // namespace

NTSTATUS XBOXAPI NtWaitForMultipleObjectsEx(ULONG Count, xmem::GuestPtr<HANDLE> Handles, ULONG WaitType,
                                            KPROCESSOR_MODE WaitMode, BOOLEAN Alertable,
                                            xmem::GuestPtr<LARGE_INTEGER> Timeout) {
    return wait_for_handles(Count, Handles.get(), WaitType, WaitMode, Alertable, Timeout.get());
}

NTSTATUS XBOXAPI NtWaitForSingleObjectEx(HANDLE Handle, KPROCESSOR_MODE WaitMode, BOOLEAN Alertable,
                                         xmem::GuestPtr<LARGE_INTEGER> Timeout) {
    return wait_for_handles(1, &Handle, WaitAny, WaitMode, Alertable, Timeout.get());
}

NTSTATUS XBOXAPI NtWaitForSingleObject(HANDLE Handle, BOOLEAN Alertable, xmem::GuestPtr<LARGE_INTEGER> Timeout) {
    return wait_for_handles(1, &Handle, WaitAny, kUserMode, Alertable, Timeout.get());
}

}  // namespace xkrnl
