#pragma once
#include <xplat/xplat.h>

#include <cstdint>
#include <optional>
#include <vector>

#include "thread_context.h"
#include "xkrnl/xbox_types.h"

namespace xkrnl::detail {

struct KernelState;
class RunToken;

// Fills a dispatcher header: no waiters (the wait list points at itself), the given type, size and state.
void init_dispatcher_header(DISPATCHER_HEADER& header, UCHAR type, UCHAR size_in_dwords, LONG signal_state);
// Whether a thread can wait on this header: events, threads and timers (spec M2 §4.1 "Types").
bool is_waitable(const DISPATCHER_HEADER& header);
// The header a thread waits on for the object `body`, or nullptr if the object cannot be waited on. File objects
// count as always signaled, because their I/O completes before the call that started it returns (M2-D4).
DISPATCHER_HEADER* waitable_header(KernelState& k, void* body);
// Whether a thread at `irql` may start a wait with this timeout. Sleeping at DISPATCH_LEVEL or above would keep the
// dispatch lock (src/ke_irql.cpp) while asleep, so NT only allows a poll (timeout 0) there. Dispatcher::wait aborts
// when this is false.
bool wait_allowed_at_irql(KIRQL irql, const LARGE_INTEGER* timeout);

// Waits and signals for dispatcher objects (spec M2 §4.2). The guest-visible DISPATCHER_HEADER is the only state:
// guest code may read SignalState directly, so it is always up to date.
//
// One global dispatcher lock guards every SignalState change, the list of waiting threads and every thread's APC
// queue. A waiting thread sleeps on its own condition variable (ThreadContext::wake); every signal wakes all waiting
// threads, and each re-checks its own objects. Rules for the lock:
//   - never call guest code while holding it;
//   - never take it recursively (xplat_cond_wait requires a single lock);
//   - never raise to DISPATCH_LEVEL while holding it: the dispatch lock always comes first (spec M2-R6).
class Dispatcher {
public:
    Dispatcher();
    ~Dispatcher();
    Dispatcher(const Dispatcher&) = delete;
    Dispatcher& operator=(const Dispatcher&) = delete;

    void lock();
    void unlock();
    bool held_by_current_thread() const;
    // With the lock held: sleeps until `self` is woken (by wake_waiters or a signal of self.wake), or until
    // `timeout_ns` have passed if given. The lock is let go while asleep and held again on return. Wake-ups can be
    // spurious, so callers loop on their own condition (and recompute the time left).
    void sleep_locked(ThreadContext& self, std::optional<uint64_t> timeout_ns = std::nullopt);
    // Wakes every waiting thread so it re-checks its objects. Call with the lock held, after changing any state.
    void wake_waiters();

    // Waits until the objects are signaled (WaitAny: one of them; WaitAll: all at the same time), the timeout
    // passes, or, if alertable and `wait_mode` is kUserMode, a user APC is queued for `self` (then runs the APCs; the
    // Xbox delivers user APCs only to alertable user-mode waits). Zero objects is a plain delay.
    // A satisfied wait consumes synchronization events and timers. Returns STATUS_WAIT_0 + index (WaitAll:
    // STATUS_WAIT_0), STATUS_TIMEOUT or STATUS_USER_APC. Takes the lock itself.
    // Timeout: null waits forever; negative is relative, positive absolute (both in 100 ns); 0 only polls.
    NTSTATUS wait(ThreadContext& self, DISPATCHER_HEADER* const* objects, uint32_t count, WAIT_TYPE type,
                  bool alertable, KPROCESSOR_MODE wait_mode, const LARGE_INTEGER* timeout);

    // Deterministic mode (spec M4b-D5): the run token every blocking point hands on. Set once, before any guest thread.
    void attach_token(RunToken* token) { token_ = token; }
    // With the lock held: sleeps on self.wake until signaled, the lock let go meanwhile. Unlike sleep_locked the thread
    // is not entered in the waiters list: only the run token wakes it (RunToken::park_until_holder_locked loops).
    void park_locked(ThreadContext& self);

    // Queues an I/O completion routine for `thread`; it runs during the thread's next alertable wait.
    void queue_user_apc(ThreadContext& thread, const UserApc& apc);

    // Each of these takes the lock, changes the state, and wakes the waiters.
    LONG set_event(KEVENT& event);       // returns the previous SignalState
    LONG reset_event(KEVENT& event);     // returns the previous SignalState
    void signal(DISPATCHER_HEADER& header);   // SignalState = 1 (a thread on exit, a timer on expiry)

private:
    NTSTATUS wait_with_token(ThreadContext& self, DISPATCHER_HEADER* const* objects, uint32_t count, WAIT_TYPE type,
                             bool alertable, KPROCESSOR_MODE wait_mode, const LARGE_INTEGER* timeout);
    RunToken* token_ = nullptr;
    xplat_mutex* lock_;
    std::vector<ThreadContext*> waiters_;
};

// NtSetEvent without its preemption point (plan ruling R13): for callers that hold a lock the run token must not change
// hands under (complete_io runs under the file object's mutex).
NTSTATUS set_event_by_handle(KernelState& k, HANDLE event, LONG* previous_state);

}  // namespace xkrnl::detail
