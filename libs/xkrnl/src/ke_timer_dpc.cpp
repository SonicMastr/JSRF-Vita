// Timers and DPCs (spec M2 §4.2). See ke_timer_dpc.h for the threading and lock order.
#include "ke_timer_dpc.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include "host_threads.h"
#include "kernel_state.h"
#include "time_util.h"
#include "xkrnl/functions.h"
#include "xkrnl/status.h"

namespace xkrnl {
namespace detail {
namespace {

void insert_locked(std::deque<KDPC*>& queue, KDPC& dpc, PVOID argument1, PVOID argument2) {
    dpc.Inserted = TRUE;
    dpc.SystemArgument1 = argument1;
    dpc.SystemArgument2 = argument2;
    queue.push_back(&dpc);
}

// KeSetTimer's due time in interrupt-time units: negative is relative, positive is absolute system time. (XAPI's
// infinite sleep, INT64_MIN at 0x00145C43, does not come through here: it goes to KeDelayExecutionThread.)
//
// The distance from now (ticks_from_now_100ns) is at most 2^63 (100 ns units, about 29000 years) and `now` is far
// below 2^63, so the sum cannot wrap around to "already due": an extreme due time is just a very distant one.
uint64_t due_interrupt_time(const KernelState& k, int64_t due) {
    return interrupt_time_100ns(k) + ticks_from_now_100ns(k, due);
}

// Removes `entry` from `container`, which must hold it. A stale Inserted flag (the guest re-initialized or copied an
// object while it was queued, which is a guest bug) would otherwise make erase(end()) undefined behavior.
template <typename Container, typename Entry>
void erase_entry(Container& container, Entry* entry, const char* what) {
    auto it = std::find(container.begin(), container.end(), entry);
    if (it == container.end()) {
        std::fprintf(stderr, "xkrnl: a %s is marked queued but is not in the queue (re-initialized while queued?)\n",
                     what);
        std::abort();
    }
    container.erase(it);
}

}  // namespace

TimerQueue::TimerQueue(KernelState& k) : k_(k), lock_(xplat_mutex_create()), changed_(xplat_cond_create()) {
    if (!lock_ || !changed_) {
        std::fprintf(stderr, "xkrnl: cannot create the timer queue's mutex or condition variable\n");
        std::abort();
    }
}

TimerQueue::~TimerQueue() {
    stop();
    xplat_cond_destroy(changed_);
    xplat_mutex_destroy(lock_);
}

void TimerQueue::start() {
    if (thread_) return;
    xplat_mutex_lock(lock_);
    stop_ = false;
    xplat_mutex_unlock(lock_);
    // Native DPCs can enter translated guest functions, so they need the same host stack floor (M15-D5).
    // Spec M18-D5: placed as the DPC role when the host gave a placement policy (pinned to CPU2 on the Vita).
    thread_ = create_host_thread(&TimerQueue::run, this, k_.config.host_thread_stack_bytes, "xbox timers and DPCs",
                                 HostThreadRole::Dpc, 0);
    if (!thread_) {
        // Without it no timer expires and no DPC runs, and the guest would hang with nothing in the log.
        std::fprintf(stderr, "xkrnl: cannot create the timer/DPC thread\n");
        std::abort();
    }
}

void TimerQueue::stop() {
    if (!thread_) return;
    xplat_mutex_lock(lock_);
    stop_ = true;
    xplat_cond_signal(changed_);
    xplat_mutex_unlock(lock_);
    xplat_thread_join(thread_);
    thread_ = nullptr;
}

BOOLEAN TimerQueue::set_timer(KTIMER& timer, uint64_t due, KDPC* dpc) {
    xplat_mutex_lock(lock_);
    const BOOLEAN was_armed = timer.Header.Inserted;
    if (!was_armed) timers_.push_back(&timer);
    timer.Header.Inserted = TRUE;
    timer.DueTime = due;
    timer.Dpc = xmem::GuestPtr<KDPC>::from(dpc);
    timer.Period = 0;   // only KeSetTimerEx sets a period, and JSRF does not import it
    k_.dispatcher.lock();
    timer.Header.SignalState = 0;
    k_.dispatcher.unlock();
    xplat_cond_signal(changed_);
    xplat_mutex_unlock(lock_);
    return was_armed;
}

BOOLEAN TimerQueue::cancel_timer(KTIMER& timer) {
    xplat_mutex_lock(lock_);
    const BOOLEAN was_armed = timer.Header.Inserted;
    if (was_armed) {
        erase_entry(timers_, &timer, "KTIMER");
        timer.Header.Inserted = FALSE;
    }
    xplat_mutex_unlock(lock_);
    return was_armed;
}

BOOLEAN TimerQueue::insert_dpc(KDPC& dpc, PVOID argument1, PVOID argument2) {
    xplat_mutex_lock(lock_);
    const bool queued = dpc.Inserted;
    if (!queued) {
        insert_locked(dpcs_, dpc, argument1, argument2);
        xplat_cond_signal(changed_);
    }
    xplat_mutex_unlock(lock_);
    return queued ? FALSE : TRUE;
}

BOOLEAN TimerQueue::remove_dpc(KDPC& dpc) {
    xplat_mutex_lock(lock_);
    const bool queued = dpc.Inserted;
    if (queued) {
        erase_entry(dpcs_, &dpc, "KDPC");
        dpc.Inserted = FALSE;
    }
    xplat_mutex_unlock(lock_);
    return queued ? TRUE : FALSE;
}

std::optional<uint64_t> TimerQueue::earliest_due_100ns() {
    xplat_mutex_lock(lock_);
    std::optional<uint64_t> earliest;
    for (const KTIMER* t : timers_) {
        if (!earliest || t->DueTime < *earliest) earliest = t->DueTime;
    }
    xplat_mutex_unlock(lock_);
    return earliest;
}

bool TimerQueue::has_queued_dpcs() {
    xplat_mutex_lock(lock_);
    const bool queued = !dpcs_.empty();
    xplat_mutex_unlock(lock_);
    return queued;
}

void TimerQueue::service(ThreadContext& self, uint64_t now_100ns) {
    xplat_mutex_lock(lock_);
    expire_due_timers(now_100ns);
    const bool dpcs_waiting = !dpcs_.empty();
    xplat_mutex_unlock(lock_);
    if (dpcs_waiting) run_queued_dpcs(self);
}

void TimerQueue::expire_due_timers(uint64_t now) {
    for (size_t i = 0; i < timers_.size();) {
        KTIMER& timer = *timers_[i];
        if (timer.DueTime > now) {
            ++i;
            continue;
        }
        timers_.erase(timers_.begin() + ptrdiff_t(i));
        timer.Header.Inserted = FALSE;
        k_.dispatcher.signal(timer.Header);
        if (timer.Dpc && !timer.Dpc->Inserted) {
            // The timer's DPC gets the system time at expiry as SystemArgument1 (low dword) and SystemArgument2
            // (high dword), as NT's KiTimerListExpire does (WRK ntos/ke/dpcsup.c). JSRF's only native timer DPC,
            // 0x0014B439, ignores them (it reads no stack argument before its RET 0x10).
            const uint64_t system_now = uint64_t(system_time_100ns(k_));
            insert_locked(dpcs_, *timer.Dpc, PVOID(uint32_t(system_now)), PVOID(uint32_t(system_now >> 32)));
        }
    }
}

bool TimerQueue::take_next_dpc(DpcCall& call) {
    xplat_mutex_lock(lock_);
    const bool found = !dpcs_.empty();
    if (found) {
        KDPC* dpc = dpcs_.front();
        dpcs_.pop_front();
        // Off the queue exactly when it is taken, so KeRemoveQueueDpc and KeInsertQueueDpc see the truth for every
        // DPC still waiting, and the routine can queue itself again. The fields are copied here, under the lock,
        // because another thread may insert the DPC again (rewriting its arguments) as soon as Inserted is clear.
        dpc->Inserted = FALSE;
        call = {dpc, dpc->DeferredRoutine, dpc->DeferredContext, dpc->SystemArgument1, dpc->SystemArgument2};
    }
    xplat_mutex_unlock(lock_);
    return found;
}

void TimerQueue::run_queued_dpcs(ThreadContext& self) {
    // DISPATCH_LEVEL first (this waits for any other thread at DISPATCH_LEVEL), then take DPCs one at a time. Only
    // as many as were queued when this round started: a DPC that queues itself again runs in the next round, after
    // the dispatch lock has been let go. That gives other threads a chance to take the lock between rounds. It is
    // not a guarantee: the lock is a std::recursive_mutex, which is not fair, so this thread can take it straight
    // back.
    // service() runs on guest threads too, which may be at APC_LEVEL: restore the level raised from (pre-flight P20).
    // The timer/DPC thread is always at PASSIVE_LEVEL, so for it this is the same as before.
    const KIRQL old_irql = raise_irql(self, DISPATCH_LEVEL);
    xplat_mutex_lock(lock_);
    size_t remaining_in_round = dpcs_.size();
    xplat_mutex_unlock(lock_);
    DpcCall call;
    while (remaining_in_round-- > 0 && take_next_dpc(call)) {
        // A guest DPC routine runs on the guest stack on a stack block (spec M4b-D13); a host one (a library's own
        // timer, spec M14-D5) by its id.
        const uint32_t args[4] = {xmem::guest(call.dpc), call.context, call.argument1, call.argument2};
        call_routine(call.routine, args, 4);
    }
    lower_irql(self, old_irql);
}

int TimerQueue::run(void* arg) {
    auto* q = static_cast<TimerQueue*>(arg);
    // DPC routines are guest code and may read fs:, so this thread has its own Xbox thread context and fake KPCR. It
    // gets the XBE's TLS layout like every guest thread, so a DPC that reaches the CRT's TLS ([StackBase +
    // _tls_index*4]) finds a real area and not the bytes in front of a pool block (spec M2 §4.3).
    ThreadContext* self = q->k_.threads.adopt(xapi_tls_size(q->k_.config.tls));
    if (!self) {
        std::fprintf(stderr, "xkrnl: cannot create a thread context for the timer/DPC thread\n");
        std::abort();
    }
    init_tls_like_xapi(*self, q->k_.config.tls);
    bind_current_thread(*self);
    // Spec M3a-R4: the vblank DPC (and so every CRI vsync thread's wake-up) is delivered by this thread. The guest
    // threads run at host priorities up to HIGH (host_priority() in thread_layout.cpp: CRI's idle-counter thread
    // 0x0013B180 is HIGHEST), and a DPC that waits behind a busy thread arrives late, which shows up as an uneven
    // 59.94 Hz. This thread mostly sleeps, so running it at the top of the guests' range costs nothing.
    // With a placement policy the DPC role's own placement (spec M18-D5: 112 on the Vita, the same level, now pinned).
    if (has_placement_policy() ? set_own_host_priority(HostThreadRole::Dpc, 0) != 0
                               : xplat_thread_set_priority(XPLAT_PRIORITY_HIGH) != 0) {
        log(LogLevel::Info, "timer/DPC thread: host priority HIGH");
    } else {
        log(LogLevel::Warn, "timer/DPC thread: could not raise the host priority (DPCs may run late under load)");
    }
    xplat_mutex_lock(q->lock_);
    while (!q->stop_) {
        const uint64_t now = interrupt_time_100ns(q->k_);
        q->expire_due_timers(now);
        if (!q->dpcs_.empty()) {
            xplat_mutex_unlock(q->lock_);
            q->run_queued_dpcs(*self);
            xplat_mutex_lock(q->lock_);
            continue;
        }
        if (q->timers_.empty()) {
            xplat_cond_wait(q->changed_, q->lock_);
        } else {
            uint64_t next = kNoDueTime;
            for (const KTIMER* t : q->timers_) next = std::min<uint64_t>(next, t->DueTime);
            // `next` is in the future (expire_due_timers took everything due). Capped so the conversion to
            // nanoseconds cannot overflow; a timer that far off just wakes the thread early to look again.
            const uint64_t wait_100ns = std::min<uint64_t>(next - now, UINT64_MAX / 100);
            xplat_cond_wait_timeout_ns(q->changed_, q->lock_, wait_100ns * 100);
        }
    }
    xplat_mutex_unlock(q->lock_);
    unbind_current_thread();
    return 0;
}

}  // namespace detail

void XBOXAPI KeInitializeDpc(xmem::GuestPtr<KDPC> Dpc, PKDEFERRED_ROUTINE DeferredRoutine, PVOID DeferredContext) {
    *Dpc = KDPC{};
    Dpc->Type = DpcObject;
    Dpc->DeferredRoutine = DeferredRoutine;
    Dpc->DeferredContext = DeferredContext;
}

BOOLEAN XBOXAPI KeInsertQueueDpc(xmem::GuestPtr<KDPC> Dpc, PVOID SystemArgument1, PVOID SystemArgument2) {
    return detail::state().timers.insert_dpc(*Dpc, SystemArgument1, SystemArgument2);
}

BOOLEAN XBOXAPI KeRemoveQueueDpc(xmem::GuestPtr<KDPC> Dpc) {
    return detail::state().timers.remove_dpc(*Dpc);
}

void XBOXAPI KeInitializeTimerEx(xmem::GuestPtr<KTIMER> Timer, ULONG Type) {
    *Timer = KTIMER{};
    // The KOBJECTS type: TimerNotificationObject (8) + Type, where Type is NotificationTimer (0) or
    // SynchronizationTimer (1).
    detail::init_dispatcher_header(Timer->Header, UCHAR(TimerNotificationObject + Type), sizeof(KTIMER) / 4, 0);
    Timer->TimerListEntry.Flink = xmem::GuestPtr<LIST_ENTRY>::from(&Timer->TimerListEntry);
    Timer->TimerListEntry.Blink = Timer->TimerListEntry.Flink;
}

BOOLEAN XBOXAPI KeSetTimer(xmem::GuestPtr<KTIMER> Timer, LARGE_INTEGER DueTime, xmem::GuestPtr<KDPC> Dpc) {
    detail::KernelState& k = detail::state();
    return k.timers.set_timer(*Timer, detail::due_interrupt_time(k, DueTime.QuadPart), Dpc.get());
}

BOOLEAN XBOXAPI KeCancelTimer(xmem::GuestPtr<KTIMER> Timer) {
    return detail::state().timers.cancel_timer(*Timer);
}

}  // namespace xkrnl
