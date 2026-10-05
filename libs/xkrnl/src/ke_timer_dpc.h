#pragma once
#include <xplat/xplat.h>

#include <atomic>
#include <cstdint>
#include <deque>
#include <optional>
#include <vector>

#include "xkrnl/xbox_types.h"

namespace xkrnl::detail {

struct KernelState;
struct ThreadContext;

// A KDPC's fields, copied under the queue lock so the routine can run without it.
struct DpcCall {
    KDPC* dpc;
    PKDEFERRED_ROUTINE routine;
    PVOID context;
    PVOID argument1;
    PVOID argument2;
};

// Writes KeTickCount once a millisecond on its own host thread (spec M2 §4.6). start() and stop() are called from one
// thread at a time (Kernel::start_services and ~Kernel).
class TickCounter {
public:
    TickCounter() = default;
    ~TickCounter();
    TickCounter(const TickCounter&) = delete;
    TickCounter& operator=(const TickCounter&) = delete;
    void start(KernelState& k);   // does nothing if already running
    void stop();                  // joins the thread; does nothing if not running

private:
    static int run(void* self);
    KernelState* k_ = nullptr;
    volatile uint32_t* tick_ = nullptr;
    std::atomic<bool> stop_{false};
    xplat_thread* thread_ = nullptr;
};

// Armed KTIMERs and queued KDPCs, and the host thread that expires the one and runs the other (spec M2 §4.2). The
// guest's KTIMER and KDPC structures live in guest memory; this keeps pointers to them.
//
// Lock order: dispatch lock -> this queue's lock -> dispatcher lock. The thread raises to DISPATCH_LEVEL before
// taking DPCs off the queue, so DPCs never run while another thread is at DISPATCH_LEVEL. It never holds this
// queue's lock while it raises, runs guest code or waits for the dispatch lock.
class TimerQueue {
public:
    explicit TimerQueue(KernelState& k);
    ~TimerQueue();
    TimerQueue(const TimerQueue&) = delete;
    TimerQueue& operator=(const TimerQueue&) = delete;

    // start() and stop() are called from one thread at a time (Kernel::start_services and ~Kernel).
    void start();   // does nothing if already running
    void stop();    // joins the thread; does nothing if not running

    // KeSetTimer: arms the timer for `due` (interrupt time) and clears its signal. TRUE if it was already armed.
    BOOLEAN set_timer(KTIMER& timer, uint64_t due, KDPC* dpc);
    BOOLEAN cancel_timer(KTIMER& timer);   // TRUE if it was armed
    BOOLEAN insert_dpc(KDPC& dpc, PVOID argument1, PVOID argument2);   // FALSE if already queued
    BOOLEAN remove_dpc(KDPC& dpc);                                       // TRUE if it was queued

    // Deterministic mode (spec M4b-D4, D5) has no timer thread: the thread that moves the clock asks for the earliest
    // due time, then calls service() at the new time. service() expires what is due and runs the queued DPCs on
    // `self` at DISPATCH_LEVEL. Call it with no kernel lock held and below DISPATCH_LEVEL (it raises; lock order).
    std::optional<uint64_t> earliest_due_100ns();   // nullopt when no timer is armed
    bool has_queued_dpcs();                          // a DPC is waiting to run (pre-flight P7)
    void service(ThreadContext& self, uint64_t now_100ns);

private:
    static int run(void* self);
    void expire_due_timers(uint64_t now);   // call with lock_ held
    void run_queued_dpcs(ThreadContext& self);
    bool take_next_dpc(DpcCall& call);      // takes lock_; false if the queue is empty

    KernelState& k_;
    xplat_mutex* lock_;
    xplat_cond* changed_;   // signaled when a timer is armed or a DPC queued, or on stop
    std::vector<KTIMER*> timers_;
    std::deque<KDPC*> dpcs_;
    bool stop_ = false;
    xplat_thread* thread_ = nullptr;
};

// Larger than any due time: the starting point when looking for the earliest one.
constexpr uint64_t kNoDueTime = UINT64_MAX;

}  // namespace xkrnl::detail
