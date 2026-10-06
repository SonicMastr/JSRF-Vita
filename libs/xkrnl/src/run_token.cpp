// The run token (spec M4b-D5, §4.2). run_token.h has the rules; wait_for_ready_locked() is the scheduling loop.
#include "run_token.h"

#include <xplat/xplat.h>

#include <algorithm>

#include "kernel_state.h"
#include "time_util.h"
#include "xkrnl/kpcr.h"

namespace xkrnl::detail {
namespace {

bool waits_on(const BlockedWait& wait, const DISPATCHER_HEADER& header) {
    for (uint32_t i = 0; i < wait.count; ++i) {
        if (wait.objects[i] == &header) return true;
    }
    return false;
}

}  // namespace

const char* describe(TokenState state) {
    switch (state) {
        case TokenState::Outside: return "outside";
        case TokenState::Ready: return "ready";
        case TokenState::Running: return "running";
        case TokenState::Blocked: return "blocked";
        case TokenState::Suspended: return "suspended";
        case TokenState::Exited: return "exited";
    }
    return "unknown";
}

RunToken::RunToken(KernelState& k, bool paced) : k_(k), paced_(paced) {}

// Read without a lock, by the thread itself. The invariant that makes this safe (see TokenSlot): a thread that is
// Running or Outside is the only reader of its own state, nobody else writes the state of such a thread, and it took the
// dispatcher lock after the last foreign write (a hand-off or a resume that made it Running happens under that lock).
bool RunToken::participates(const ThreadContext& t) const {
    return t.token.state != TokenState::Outside;
}

bool RunToken::is_holder(const ThreadContext* t) const {
    return t != nullptr && holder_.load() == t;
}

TokenProgress RunToken::progress() const {
    TokenProgress p;
    p.progress = progress_.load();
    p.handoffs = handoffs_.load();
    p.has_holder = holder_.load() != nullptr;
    p.pacing = pacing_.load();
    p.holder_id = holder_id_.load();
    p.holder_host_thread = holder_host_thread_.load();
    return p;
}

void RunToken::add_locked(ThreadContext& t, bool suspended) {
    const auto by_id = [](const ThreadContext* a, const ThreadContext* b) { return a->unique_id < b->unique_id; };
    threads_.insert(std::lower_bound(threads_.begin(), threads_.end(), &t, by_id), &t);
    if (suspended) {
        t.token.state = TokenState::Suspended;
    } else {
        make_ready_locked(t, /*at_front=*/false);
    }
}

void RunToken::forget_locked(ThreadContext& t) {
    threads_.erase(std::remove(threads_.begin(), threads_.end(), &t), threads_.end());
    t.token.state = TokenState::Outside;
    if (holder_.load() == &t) {
        holder_ = nullptr;   // it was handed the idle token at add_locked: pass it on
        hand_idle_token_locked();
    }
}

void RunToken::make_ready_locked(ThreadContext& t, bool at_front, bool hand_idle) {
    t.token.state = TokenState::Ready;
    t.token.ready_order = at_front ? next_front_-- : next_back_++;
    if (hand_idle) hand_idle_token_locked();
}

// An idle token (no holder: the first thread, or after an idle stop, amendment A11) goes to the best ready thread at
// once (pre-flight P19), unless an exiting thread is between its two halves (pre-flight P1).
void RunToken::hand_idle_token_locked() {
    if (holder_.load() != nullptr || handing_over_) return;
    if (ThreadContext* best = best_ready_locked()) hand_to_locked(*best, /*counts_as_progress=*/true);
}

ThreadContext* RunToken::best_ready_locked() const {
    ThreadContext* best = nullptr;
    // threads_ is in kernel-thread-id order, so of two candidates equal in priority and order the lower id stays.
    for (ThreadContext* t : threads_) {
        if (t->token.state != TokenState::Ready) continue;
        const bool better = !best || t->base_priority > best->base_priority ||
                            (t->base_priority == best->base_priority && t->token.ready_order < best->token.ready_order);
        if (better) best = t;
    }
    return best;
}

void RunToken::hand_to_locked(ThreadContext& next, bool counts_as_progress) {
    next.token.state = TokenState::Running;
    if (holder_.load() != &next) {
        holder_ = &next;
        holder_id_ = next.unique_id;
        holder_host_thread_ = next.token.host_thread_id;
        ++handoffs_;
        // Pre-flight P5: two threads handing the token back and forth with Sleep(0) or preemption are not progress,
        // so the watchdog still sees such a livelock.
        if (counts_as_progress) ++progress_;
    }
    xplat_cond_signal(next.wake);
}

void RunToken::park_until_holder_locked(ThreadContext& self) {
    // Wake-ups can be spurious (NtResumeThread's own signal, for one), so loop on the holder.
    while (holder_.load() != &self) k_.dispatcher.park_locked(self);
}

void RunToken::wait_for_turn_locked(ThreadContext& self) {
    self.token.host_thread_id = xplat_thread_current_id();
    park_until_holder_locked(self);
    holder_host_thread_ = self.token.host_thread_id;   // a thread may be handed the token before its host thread runs
    if (!pacing_origin_ns_) pacing_origin_ns_ = xplat_monotonic_ns() - k_.clock->now_ns();   // amendment A12
}

void RunToken::block_locked(ThreadContext& self, const BlockedWait& wait) {
    self.token.wait = wait;
    self.token.state = TokenState::Blocked;
    schedule_locked(self);
    self.token.wait = BlockedWait{};
}

void RunToken::yield_locked(ThreadContext& self) {
    // A wait whose deadline the holder's own clock reads have passed is ready now (fix round 1): otherwise a guest
    // loop of {read the clock, Sleep(0)} would never let an expired sleeper run. A Sleep(0) spin that never reads the
    // clock stays a livelock (virtual time does not move, so nothing expires); yields are not progress, so the
    // watchdog reports it.
    ready_timed_out_locked(k_.clock->now_ns());
    ThreadContext* best = best_ready_locked();
    if (!best || best->base_priority < self.base_priority) return;   // nobody of equal or higher priority is waiting
    make_ready_locked(self, /*at_front=*/false, /*hand_idle=*/false);
    hand_to_locked(*best, /*counts_as_progress=*/false);
    park_until_holder_locked(self);
}

void RunToken::suspend_self_locked(ThreadContext& self) {
    self.token.state = TokenState::Suspended;
    schedule_locked(self);
}

void RunToken::exit_choose_locked(ThreadContext& self) {
    self.token.state = TokenState::Exited;
    threads_.erase(std::remove(threads_.begin(), threads_.end(), &self), threads_.end());
    // Pre-flight P1: nobody may run before this thread's pool blocks are freed (finish_guest_thread destroys its
    // context between this call and exit_hand_on_locked). No other thread may take the token meanwhile: handing_over_
    // keeps a readied thread from taking it as an idle token.
    handing_over_ = true;
    // Due timers and DPCs still run on this thread (it is bound and has its context), and the clock moves until a
    // thread is ready or nothing is scheduled. exit_hand_on_locked chooses again: the frees ready nobody.
    // holder_ still names this thread meanwhile (fix round 1): the DPCs it runs read the clock and stall, and only the
    // holder's reads step the clock (amendment A5); the watchdog also sees who is working.
    wait_for_ready_locked(self);
    holder_ = nullptr;
    holder_id_ = 0;
    holder_host_thread_ = 0;
}

void RunToken::exit_hand_on_locked() {
    handing_over_ = false;
    if (ThreadContext* next = best_ready_locked()) {
        hand_to_locked(*next, /*counts_as_progress=*/true);
    } else {
        go_idle_locked();
    }
}

void RunToken::signaled_locked(const DISPATCHER_HEADER& header) {
    for (ThreadContext* t : threads_) {   // kernel-thread-id order (spec §4.2)
        if (t->token.state == TokenState::Blocked && waits_on(t->token.wait, header))
            make_ready_locked(*t, /*at_front=*/false, /*hand_idle=*/false);
    }
    hand_idle_token_locked();   // pre-flight P19: an idle token goes to the best of them, not to the first
}

void RunToken::apc_queued_locked(ThreadContext& t) {
    if (t.token.state == TokenState::Blocked && t.token.wait.wakes_on_user_apc) make_ready_locked(t, false);
}

void RunToken::resumed_locked(ThreadContext& t) {
    if (t.token.state == TokenState::Suspended) make_ready_locked(t, false);
}

void RunToken::suspended_before_start_locked(ThreadContext& t) {
    if (t.token.state == TokenState::Ready) t.token.state = TokenState::Suspended;
}

std::optional<uint64_t> RunToken::earliest_wait_deadline_locked() const {
    std::optional<uint64_t> earliest;
    for (const ThreadContext* t : threads_) {
        const std::optional<uint64_t>& deadline = t->token.wait.deadline_ns;
        if (t->token.state == TokenState::Blocked && deadline && (!earliest || *deadline < *earliest)) earliest = deadline;
    }
    return earliest;
}

void RunToken::ready_timed_out_locked(uint64_t now_ns) {
    for (ThreadContext* t : threads_) {   // kernel-thread-id order
        const std::optional<uint64_t>& deadline = t->token.wait.deadline_ns;
        if (t->token.state == TokenState::Blocked && deadline && *deadline <= now_ns)
            make_ready_locked(*t, /*at_front=*/false, /*hand_idle=*/false);
    }
    // No idle hand-off: every caller either holds the token or is an exiting thread between its two halves.
}

// Until some thread is ready: run what is due (expired timers and queued DPCs, on `self` at DISPATCH_LEVEL, spec
// M4b-D5), ready the waits whose deadline has passed, and if still nothing is ready, move the clock to the earliest
// deadline (spec M4b-D4 (a)). Returns the ready thread to hand the token to, or nullptr when nothing is ready or
// scheduled. Called and returns with the dispatcher lock held; lets go of it for service() (which takes the timer-queue
// lock and raises: AGENTS lock order) and pacing.
//
// It gives up (returns nullptr, which the caller reports as a deadlock, amendment A11) when
//   - no guest thread remains: nothing could be readied, so the clock stays where it is; or
//   - the clock has moved for kDeadlockSpanNs of virtual time by armed timers alone, with no thread readied meanwhile
//     and no blocked wait holding a deadline: a periodic timer (a DPC that arms it again) must not hide a deadlock.
ThreadContext* RunToken::wait_for_ready_locked(ThreadContext& self) {
    std::optional<uint64_t> timers_only_since_ns;   // the clock when its moves became timers-only
    for (;;) {
        k_.dispatcher.unlock();
        k_.timers.service(self, interrupt_time_100ns(k_));
        k_.dispatcher.lock();
        ready_timed_out_locked(k_.clock->now_ns());   // the holder's clock reads may have passed a deadline
        if (ThreadContext* next = best_ready_locked()) return next;
        if (threads_.empty()) return nullptr;
        std::optional<uint64_t> target = earliest_wait_deadline_locked();
        const bool has_wait_deadline = target.has_value();
        if (has_wait_deadline) timers_only_since_ns.reset();
        k_.dispatcher.unlock();
        // Pre-flight P7: a DPC may have queued another DPC; it runs before anything is decided.
        if (k_.timers.has_queued_dpcs()) {
            k_.dispatcher.lock();
            continue;
        }
        if (const std::optional<uint64_t> due = k_.timers.earliest_due_100ns()) {
            const uint64_t due_ns = *due > UINT64_MAX / 100 ? UINT64_MAX : *due * 100;
            if (!target || due_ns < *target) target = due_ns;
        }
        if (!target) {
            k_.dispatcher.lock();
            return nullptr;
        }
        if (!has_wait_deadline) {
            const uint64_t now = k_.clock->now_ns();
            if (!timers_only_since_ns) timers_only_since_ns = now;
            if (now - *timers_only_since_ns >= kDeadlockSpanNs) {
                k_.dispatcher.lock();
                return nullptr;
            }
        }
        pace_until(*target);
        const uint64_t before = k_.clock->now_ns();
        k_.clock->advance_to(*target);
        if (k_.clock->now_ns() > before) ++progress_;   // a move that did not move the clock is not progress
        k_.dispatcher.lock();
        ready_timed_out_locked(k_.clock->now_ns());
    }
}

// The holder `self` stops running (it blocked or suspended itself): hand the token on, then sleep until it comes back.
void RunToken::schedule_locked(ThreadContext& self) {
    if (ThreadContext* next = wait_for_ready_locked(self)) {
        hand_to_locked(*next, /*counts_as_progress=*/true);
    } else {
        go_idle_locked();
    }
    park_until_holder_locked(self);
}

void RunToken::go_idle_locked() {
    holder_ = nullptr;
    holder_id_ = 0;
    holder_host_thread_ = 0;
    if (threads_.empty()) return;   // every guest thread has exited: nothing is stuck
    // Amendment A11: nothing can run, nothing is scheduled, and guest threads remain.
    const std::string message =
        "lockstep: deadlock (no guest thread can run and nothing is scheduled): " + describe_threads_locked();
    // Pre-flight P6: the log line and the host's hook (ExitProcess in jsrf.exe: exit code 4) run without the lock.
    k_.dispatcher.unlock();
    log(LogLevel::Error, "%s", message.c_str());
    if (k_.hooks.lockstep_failed) k_.hooks.lockstep_failed(message.c_str());
    k_.dispatcher.lock();
}

std::string RunToken::describe_threads_locked() const {
    std::string text;
    for (const ThreadContext* t : threads_) {
        if (!text.empty()) text += ", ";
        text += "thread " + std::to_string(t->unique_id) + " " + describe(t->token.state);
        if (t->token.state == TokenState::Blocked) {
            const std::optional<uint64_t>& deadline = t->token.wait.deadline_ns;
            text += deadline ? " (until " + std::to_string(*deadline / 1000) + " us)" : " (no deadline)";
        }
    }
    return text;
}

void RunToken::pace_until(uint64_t virtual_ns) {
    if (!paced_ || !pacing_origin_ns_) return;
    const uint64_t due = *pacing_origin_ns_ + virtual_ns;
    const uint64_t now = xplat_monotonic_ns();
    if (now >= due) return;   // behind host time: run as fast as possible until it catches up
    pacing_ = true;
    xplat_sleep_ns(due - now);
    pacing_ = false;
}

void RunToken::preempt_point(ThreadContext* caller) {
    // Amendment A6: only the running holder below DISPATCH_LEVEL yields (NT defers dispatching while IRQL is raised).
    if (!is_holder(caller) || caller->kpcr[kpcr_off::Irql] >= DISPATCH_LEVEL) return;
    k_.dispatcher.lock();
    ready_timed_out_locked(k_.clock->now_ns());   // an expired wait is ready, and may outrank the caller (fix round 1)
    ThreadContext* best = best_ready_locked();
    if (caller->token.state == TokenState::Running && best && best->base_priority > caller->base_priority) {
        // NT's KiReadyThread: a preempted thread goes to the front of its priority's queue.
        make_ready_locked(*caller, /*at_front=*/true, /*hand_idle=*/false);
        hand_to_locked(*best, /*counts_as_progress=*/false);
        park_until_holder_locked(*caller);
    }
    k_.dispatcher.unlock();
}

}  // namespace xkrnl::detail
