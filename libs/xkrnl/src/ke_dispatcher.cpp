#include "ke_dispatcher.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <optional>

#include "kernel_state.h"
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
    const int64_t t = timeout->QuadPart;
    if (t == 0) return now;   // poll
    uint64_t ticks;           // how long to wait, in 100 ns
    if (t < 0) {
        // Relative. The magnitude is computed unsigned: -t overflows for INT64_MIN, which is exactly what XAPI's
        // SleepEx builds for INFINITE (0x8000000000000000, at 0x00145C43).
        ticks = uint64_t(0) - uint64_t(t);
    } else {
        const int64_t remaining = t - system_time_100ns();   // absolute system time
        if (remaining <= 0) return now;
        ticks = uint64_t(remaining);
    }
    // More than fits in 64 bits of nanoseconds (about 584 years) is as good as forever; converting it would wrap.
    if (ticks > (UINT64_MAX - now) / 100) return std::nullopt;
    return now + ticks * 100;
}

// A satisfied wait consumes synchronization objects: they go back to non-signaled.
void consume(DISPATCHER_HEADER& h) {
    if (h.Type == EventSynchronizationObject || h.Type == TimerSynchronizationObject) h.SignalState = 0;
}

DISPATCHER_HEADER& always_signaled() {
    static DISPATCHER_HEADER header = [] {
        DISPATCHER_HEADER h{};
        init_dispatcher_header(h, EventNotificationObject, sizeof(KEVENT) / 4, 1);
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
    header.WaitListHead.Flink = &header.WaitListHead;
    header.WaitListHead.Blink = &header.WaitListHead;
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
    const bool deliver_apcs = alertable && wait_mode == kUserMode;
    const std::optional<uint64_t> deadline = deadline_for(timeout);
    lock();
    for (;;) {
        if (count > 0 && type == WaitAny) {
            for (uint32_t i = 0; i < count; ++i) {
                if (objects[i]->SignalState > 0) {
                    consume(*objects[i]);
                    unlock();
                    return STATUS_WAIT_0 + NTSTATUS(i);
                }
            }
        } else if (count > 0) {
            const bool all = std::all_of(objects, objects + count, [](const DISPATCHER_HEADER* h) {
                return h->SignalState > 0;
            });
            if (all) {
                for (uint32_t i = 0; i < count; ++i) consume(*objects[i]);
                unlock();
                return STATUS_WAIT_0;
            }
        }
        if (deliver_apcs && !self.apcs.empty()) {
            std::vector<UserApc> apcs;
            apcs.swap(self.apcs);
            unlock();
            for (const UserApc& apc : apcs) apc.routine(apc.context, apc.iosb, 0);   // guest code: never under the lock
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

void Dispatcher::queue_user_apc(ThreadContext& thread, const UserApc& apc) {
    lock();
    thread.apcs.push_back(apc);
    xplat_cond_signal(thread.wake);
    unlock();
}

LONG Dispatcher::set_event(KEVENT& event) {
    lock();
    const LONG previous = event.Header.SignalState;
    event.Header.SignalState = 1;
    wake_waiters();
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
    unlock();
}

}  // namespace detail

LONG XBOXAPI KeSetEvent(KEVENT* Event, LONG /*Increment*/, BOOLEAN /*Wait*/) {
    // Increment is a priority boost and Wait an optimization hint for the caller's next wait; neither changes what
    // the event does.
    return detail::state().dispatcher.set_event(*Event);
}

NTSTATUS XBOXAPI NtCreateEvent(HANDLE* EventHandle, OBJECT_ATTRIBUTES* ObjectAttributes, ULONG EventType,
                               BOOLEAN InitialState) {
    *EventHandle = nullptr;
    if (ObjectAttributes && ObjectAttributes->ObjectName) {
        detail::warn_once("NtCreateEvent", 0,
                          "named events are not supported (ruling R6); returning STATUS_NOT_IMPLEMENTED");
        return STATUS_NOT_IMPLEMENTED;
    }
    if (EventType != NotificationEvent && EventType != SynchronizationEvent) return STATUS_INVALID_PARAMETER;
    detail::KernelState& k = detail::state();
    auto* event = static_cast<KEVENT*>(k.ob.create(k.ob.event_type, sizeof(KEVENT)));
    if (!event) return STATUS_INSUFFICIENT_RESOURCES;
    detail::init_dispatcher_header(event->Header, UCHAR(EventType), sizeof(KEVENT) / 4, InitialState ? 1 : 0);
    const NTSTATUS status = k.ob.insert_handle(event, EventHandle);
    k.ob.dereference(event);   // from now on the handle holds the only reference
    return status;
}

NTSTATUS XBOXAPI NtSetEvent(HANDLE EventHandle, LONG* PreviousState) {
    detail::KernelState& k = detail::state();
    void* body = nullptr;
    const NTSTATUS status = k.ob.reference_by_handle(EventHandle, k.ob.event_type.guest, &body);
    if (!nt_success(status)) return status;
    const LONG previous = k.dispatcher.set_event(*static_cast<KEVENT*>(body));
    if (PreviousState) *PreviousState = previous;
    k.ob.dereference(body);
    return STATUS_SUCCESS;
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
                                       BOOLEAN Alertable, LARGE_INTEGER* Timeout) {
    auto* header = static_cast<DISPATCHER_HEADER*>(Object);
    if (!detail::is_waitable(*header)) {
        detail::warn_once("KeWaitForSingleObject", header->Type,
                          "cannot wait on this dispatcher object type; returning STATUS_NOT_IMPLEMENTED");
        return STATUS_NOT_IMPLEMENTED;
    }
    return detail::state().dispatcher.wait(detail::current_thread(), &header, 1, WaitAny, Alertable != 0, WaitMode,
                                        Timeout);
}

NTSTATUS XBOXAPI NtWaitForMultipleObjectsEx(ULONG Count, HANDLE* Handles, ULONG WaitType, KPROCESSOR_MODE WaitMode,
                                            BOOLEAN Alertable, LARGE_INTEGER* Timeout) {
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
            const OBJECT_TYPE* type = detail::ObjectManager::header_of(bodies[referenced])->Type;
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

NTSTATUS XBOXAPI NtWaitForSingleObjectEx(HANDLE Handle, KPROCESSOR_MODE WaitMode, BOOLEAN Alertable,
                                         LARGE_INTEGER* Timeout) {
    return NtWaitForMultipleObjectsEx(1, &Handle, WaitAny, WaitMode, Alertable, Timeout);
}

NTSTATUS XBOXAPI NtWaitForSingleObject(HANDLE Handle, BOOLEAN Alertable, LARGE_INTEGER* Timeout) {
    return NtWaitForMultipleObjectsEx(1, &Handle, WaitAny, kUserMode, Alertable, Timeout);
}

}  // namespace xkrnl
