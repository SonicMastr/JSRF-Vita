#pragma once
// The run token (spec M4b-D5, §4.2). In deterministic mode exactly one guest thread runs guest code at a time, like the
// Xbox's one CPU: the one that holds the token. The token changes hands only inside the kernel:
//   - when the holder blocks (a dispatcher wait or delay that is not yet satisfied), suspends itself, or exits;
//   - at a zero-length delay below DISPATCH_LEVEL, to a ready thread of equal or higher priority (amendment A13);
//   - at a preemption point (the end of KeSetEvent, NtSetEvent, NtResumeThread, RtlLeaveCriticalSection,
//     PsCreateSystemThreadEx), to a ready thread of strictly higher priority (amendment A6).
// The next holder is the ready thread with the highest Xbox priority (ThreadContext::base_priority, plan ruling R4),
// then the earliest to become ready, then the lowest kernel thread id. When nothing is ready, the thread giving up the
// token runs the expired timers and queued DPCs at DISPATCH_LEVEL, moves the virtual clock to the earliest deadline (a
// wait's or a timer's), and readies the waits that timed out. A woken waiter re-checks its wait once it holds the
// token. Participants are the guest threads the kernel starts; adopted host threads stay outside (plan ruling R3).
//
// An exiting thread hands on in two halves (pre-flight P1): exit_choose_locked() runs what is due and finds a ready
// thread while nobody holds the token; finish_guest_thread() then frees the thread's pool blocks; exit_hand_on_locked()
// hands the token on. So the next holder's first pool allocations land in the same place on every run.
//
// Locking: every token state is guarded by the dispatcher lock (ke_dispatcher.h). The _locked functions are called
// with it held; they let go of it while the thread sleeps, runs timers and DPCs (lock order: dispatch lock, timer-queue
// lock, dispatcher lock), paces, or reports a deadlock. preempt_point() takes it itself.
#include <atomic>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "xkrnl/xbox_types.h"

namespace xkrnl::detail {

struct KernelState;
struct ThreadContext;

// Spec §4.2 "States per guest thread"; Outside is a thread that does not take part (plan ruling R3).
enum class TokenState : uint8_t { Outside, Ready, Running, Blocked, Suspended, Exited };
const char* describe(TokenState state);

// What a Blocked thread waits for, so signals know whom to ready.
struct BlockedWait {
    DISPATCHER_HEADER* const* objects = nullptr;
    uint32_t count = 0;
    bool wakes_on_user_apc = false;        // an alertable user-mode wait: a queued user APC readies it
    std::optional<uint64_t> deadline_ns;   // virtual time at which it times out; nullopt: never
};

// A thread's token bookkeeping (a member of ThreadContext), guarded by the dispatcher lock. The one unlocked reader is
// RunToken::participates(), called by the thread on itself: while a thread is Running or Outside, nobody else writes
// its state, and the thread re-took the dispatcher lock after the last write another thread made (the hand-off that made
// it Running, or the add_locked before its host thread existed).
struct TokenSlot {
    TokenState state = TokenState::Outside;
    int64_t ready_order = 0;       // lower runs first among equal priorities; a preempted holder gets a negative one
    BlockedWait wait;
    uint64_t host_thread_id = 0;   // xplat_thread_current_id() of its host thread, for the watchdog's EIP sample
};

// What the watchdog reads without a lock (amendment A2).
struct TokenProgress {
    uint64_t progress = 0;   // grows at every blocking or exit hand-off to another thread and every clock move
    uint64_t handoffs = 0;   // grows at every hand-off to another thread, yields and preemptions included
    bool has_holder = false;
    bool pacing = false;     // the holder sleeps until host time catches up (paced mode): not stuck
    uint32_t holder_id = 0;
    uint64_t holder_host_thread = 0;
};

class RunToken {
public:
    RunToken(KernelState& k, bool paced);
    RunToken(const RunToken&) = delete;
    RunToken& operator=(const RunToken&) = delete;

    bool participates(const ThreadContext& t) const;
    // No lock needed: only the holder hands the token on, so a thread that sees itself as holder stays holder.
    bool is_holder(const ThreadContext* t) const;
    TokenProgress progress() const;

    // ---- With the dispatcher lock held ----
    void add_locked(ThreadContext& t, bool suspended);   // a new guest thread joins (Ready or Suspended)
    void forget_locked(ThreadContext& t);                // its host thread could not be started
    void wait_for_turn_locked(ThreadContext& self);      // a thread's start (the start gate): sleeps until it holds the token
    void block_locked(ThreadContext& self, const BlockedWait& wait);
    void yield_locked(ThreadContext& self);              // a zero-length delay below DISPATCH_LEVEL (amendment A13)
    void suspend_self_locked(ThreadContext& self);
    // The two halves of a thread's exit (pre-flight P1); finish_guest_thread frees the thread's context in between.
    void exit_choose_locked(ThreadContext& self);   // leaves the token unheld; runs what is due until a thread is ready
    void exit_hand_on_locked();                     // hands the token to the best ready thread, or goes idle
    void signaled_locked(const DISPATCHER_HEADER& header);
    void apc_queued_locked(ThreadContext& t);
    void resumed_locked(ThreadContext& t);               // its suspend count reached 0
    void suspended_before_start_locked(ThreadContext& t);
    std::string describe_threads_locked() const;

    // ---- With no kernel lock held ----
    void preempt_point(ThreadContext* caller);

private:
    void schedule_locked(ThreadContext& self);
    ThreadContext* wait_for_ready_locked(ThreadContext& self);
    ThreadContext* best_ready_locked() const;
    // hand_idle = false: the caller readies several threads and hands an idle token to the best of them afterwards.
    void make_ready_locked(ThreadContext& t, bool at_front, bool hand_idle = true);
    void hand_idle_token_locked();
    // counts_as_progress: blocking and exit hand-offs do; yields and preemptions do not (pre-flight P5).
    void hand_to_locked(ThreadContext& next, bool counts_as_progress);
    void park_until_holder_locked(ThreadContext& self);
    std::optional<uint64_t> earliest_wait_deadline_locked() const;
    void ready_timed_out_locked(uint64_t now_ns);
    void go_idle_locked();
    void pace_until(uint64_t virtual_ns);

    // Virtual time the clock may move by armed timers alone, with no thread readied, before the run counts as deadlocked
    // (amendments A2, A11).
    static constexpr uint64_t kDeadlockSpanNs = 10'000'000'000ull;

    KernelState& k_;
    const bool paced_;
    std::vector<ThreadContext*> threads_;   // participants that have not exited, in kernel-thread-id order
    std::atomic<ThreadContext*> holder_{nullptr};
    std::atomic<uint32_t> holder_id_{0};
    std::atomic<uint64_t> holder_host_thread_{0};
    std::atomic<uint64_t> progress_{0};
    std::atomic<uint64_t> handoffs_{0};
    std::atomic<bool> pacing_{false};
    bool handing_over_ = false;   // an exiting thread is between exit_choose_locked and exit_hand_on_locked
    int64_t next_back_ = 1;
    int64_t next_front_ = 0;
    std::optional<uint64_t> pacing_origin_ns_;   // host time of virtual time 0 (amendment A12)
};

}  // namespace xkrnl::detail
