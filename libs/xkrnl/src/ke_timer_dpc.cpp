// Timers and DPCs (spec M2 §4.2). See ke_timer_dpc.h for the threading and lock order.
#include "ke_timer_dpc.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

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

// KeSetTimer's due time in interrupt-time units: negative is relative, positive is absolute system time. Anything
// that does not fit in 64 bits becomes kTimerNever instead of wrapping around to "already due".
uint64_t due_interrupt_time(const KernelState& k, int64_t due) {
    const uint64_t now = interrupt_time_100ns(k);
    uint64_t ticks;   // how far from now, in 100 ns
    if (due < 0) {
        // The magnitude is computed unsigned: -due overflows for INT64_MIN, which is what XAPI's SleepEx builds for
        // INFINITE (0x8000000000000000, at 0x00145C43).
        ticks = uint64_t(0) - uint64_t(due);
    } else {
        const int64_t remaining = due - system_time_100ns();
        if (remaining <= 0) return now;
        ticks = uint64_t(remaining);
    }
    return ticks > kTimerNever - now ? kTimerNever : now + ticks;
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
    thread_ = xplat_thread_create(&TimerQueue::run, this, 0, "xbox timers and DPCs");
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
    timer.Dpc = dpc;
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
        timers_.erase(std::find(timers_.begin(), timers_.end(), &timer));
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
        dpcs_.erase(std::find(dpcs_.begin(), dpcs_.end(), &dpc));
        dpc.Inserted = FALSE;
    }
    xplat_mutex_unlock(lock_);
    return queued ? TRUE : FALSE;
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
            // Like the Xbox kernel, the DPC gets the due time as its two system arguments (low part, high part).
            insert_locked(dpcs_, *timer.Dpc, reinterpret_cast<PVOID>(uintptr_t(uint32_t(timer.DueTime))),
                          reinterpret_cast<PVOID>(uintptr_t(uint32_t(timer.DueTime >> 32))));
        }
    }
}

void TimerQueue::run_queued_dpcs(ThreadContext& self) {
    // DISPATCH_LEVEL first (this waits for any other thread at DISPATCH_LEVEL), then take the queue.
    raise_irql(self, DISPATCH_LEVEL);
    xplat_mutex_lock(lock_);
    std::deque<KDPC*> ready;
    ready.swap(dpcs_);
    for (KDPC* dpc : ready) dpc->Inserted = FALSE;   // off the queue before it runs, so it can queue itself again
    xplat_mutex_unlock(lock_);
    for (KDPC* dpc : ready) dpc->DeferredRoutine(dpc, dpc->DeferredContext, dpc->SystemArgument1, dpc->SystemArgument2);
    lower_irql(self, PASSIVE_LEVEL);
}

int TimerQueue::run(void* arg) {
    auto* q = static_cast<TimerQueue*>(arg);
    // DPC routines are guest code and may read fs:, so this thread has its own Xbox thread context and fake KPCR.
    ThreadContext* self = q->k_.threads.adopt();
    if (!self) {
        std::fprintf(stderr, "xkrnl: cannot create a thread context for the timer/DPC thread\n");
        std::abort();
    }
    bind_current_thread(*self);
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
            uint64_t next = kTimerNever;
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

void XBOXAPI KeInitializeDpc(KDPC* Dpc, PKDEFERRED_ROUTINE DeferredRoutine, PVOID DeferredContext) {
    *Dpc = KDPC{};
    Dpc->Type = DpcObject;
    Dpc->DeferredRoutine = DeferredRoutine;
    Dpc->DeferredContext = DeferredContext;
}

BOOLEAN XBOXAPI KeInsertQueueDpc(KDPC* Dpc, PVOID SystemArgument1, PVOID SystemArgument2) {
    return detail::state().timers.insert_dpc(*Dpc, SystemArgument1, SystemArgument2);
}

BOOLEAN XBOXAPI KeRemoveQueueDpc(KDPC* Dpc) {
    return detail::state().timers.remove_dpc(*Dpc);
}

void XBOXAPI KeInitializeTimerEx(KTIMER* Timer, ULONG Type) {
    *Timer = KTIMER{};
    // The KOBJECTS type: TimerNotificationObject (8) + Type, where Type is NotificationTimer (0) or
    // SynchronizationTimer (1).
    detail::init_dispatcher_header(Timer->Header, UCHAR(TimerNotificationObject + Type), sizeof(KTIMER) / 4, 0);
    Timer->TimerListEntry.Flink = &Timer->TimerListEntry;
    Timer->TimerListEntry.Blink = &Timer->TimerListEntry;
}

BOOLEAN XBOXAPI KeSetTimer(KTIMER* Timer, LARGE_INTEGER DueTime, KDPC* Dpc) {
    detail::KernelState& k = detail::state();
    return k.timers.set_timer(*Timer, detail::due_interrupt_time(k, DueTime.QuadPart), Dpc);
}

BOOLEAN XBOXAPI KeCancelTimer(KTIMER* Timer) {
    return detail::state().timers.cancel_timer(*Timer);
}

}  // namespace xkrnl
