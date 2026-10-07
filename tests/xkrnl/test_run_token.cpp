// The run token (spec M4b-D5, §4.2; plan Task 5). Each scenario starts a root guest thread from the test's main thread,
// which stays outside the token (plan ruling R3) and only waits, in host time, for the root to end. The root creates
// the other threads, so the order in which they run is decided by the token alone. Every scenario's trace is checked
// against an order worked out by hand from the rules, and the ordering scenarios are repeated 50 times: real host
// threads run them, and the trace must not depend on how the host schedules them.
#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/kernel.h>
#include <xkrnl/kpcr.h>
#include <xkrnl/status.h>
#include <xplat/xplat.h>

#include <atomic>
#include <mutex>
#include <string>
#include <vector>

#include "io_constants.h"
#include "kernel_fixture.h"
#include "kernel_state.h"

using namespace xkrnl;

namespace {

// Guest-thread functions use CHECK, never REQUIRE: a REQUIRE throws, and an exception must not leave a guest thread.
std::mutex g_trace_lock;
std::vector<std::string> g_trace;

void trace(const std::string& what) {
    // Only the run token's holder runs guest code (spec M4b-D5): every traced step is made while holding it.
    CHECK(detail::state().token->is_holder(&detail::current_thread()));
    std::lock_guard<std::mutex> guard(g_trace_lock);
    g_trace.push_back(what);
}

// Virtual milliseconds, read without moving the clock (the scenarios' delays are whole milliseconds).
uint64_t virtual_ms() {
    return detail::state().clock->now_ns() / 1'000'000;
}

HANDLE start(PKSTART_ROUTINE routine, PVOID context = 0, bool suspended = false) {
    HANDLE h = 0;
    CHECK(PsCreateSystemThreadEx(g(&h), 0, 0, 0, nullptr, routine, context, suspended ? TRUE : FALSE, FALSE, 0) ==
          STATUS_SUCCESS);
    return h;
}

// KeSetBasePriorityThread takes the thread object; a thread that has not started yet keeps the value for its start.
void set_priority(HANDLE thread, LONG priority) {
    detail::KernelState& k = detail::state();
    void* body = nullptr;
    // The kernel's own lookup (any object type), as NtWaitForMultipleObjectsEx does.
    if (k.ob.reference_by_handle(thread, nullptr, &body) != STATUS_SUCCESS) {
        CHECK_MESSAGE(false, "no thread object behind the handle");
        return;
    }
    KeSetBasePriorityThread(xmem::guest(body), priority);
    k.ob.dereference(body);
}

void set_own_priority(LONG priority) {
    KeSetBasePriorityThread(xmem::guest(detail::current_thread().kthread), priority);
}

void delay_ms(int64_t ms) {
    LARGE_INTEGER interval = relative_ms(ms);
    KeDelayExecutionThread(kKernelMode, FALSE, g(&interval));
}

void wait_all(std::vector<HANDLE> handles) {
    NtWaitForMultipleObjectsEx(ULONG(handles.size()), g(handles.data(), handles.size()), WaitAll, kKernelMode, FALSE, nullptr);
    for (HANDLE h : handles) NtClose(h);
}

// The kernel objects some scenarios share between their threads (defined with those scenarios below): guest memory,
// so each scenario allocates them in its own fixture's block.
extern KTIMER* g_timer;
extern KDPC* g_dpc;
extern KEVENT* g_kevent;
extern RTL_CRITICAL_SECTION* g_section;

void allocate_shared_objects(KernelFixture& f) {
    g_timer = &f.block.object<KTIMER>();
    g_dpc = &f.block.object<KDPC>();
    g_kevent = &f.block.object<KEVENT>();
    g_section = &f.block.object<RTL_CRITICAL_SECTION>();
}

// Runs `root` as the first guest thread of a fresh deterministic kernel and returns what the threads traced.
std::vector<std::string> run_scenario(PKSTART_ROUTINE root, HostHooks hooks = {}) {
    {
        std::lock_guard<std::mutex> guard(g_trace_lock);
        g_trace.clear();
    }
    KernelFixture f(hooks, /*deterministic=*/true);
    allocate_shared_objects(f);
    HANDLE h = start(root);
    LARGE_INTEGER ten_seconds = relative_ms(10'000);
    CHECK(NtWaitForSingleObject(h, FALSE, g(&ten_seconds)) == STATUS_WAIT_0);
    NtClose(h);
    std::lock_guard<std::mutex> guard(g_trace_lock);
    return g_trace;
}

// ---- Scenario: delays. A, B and C (created in that order, equal priority) trace and sleep 3, 2 and 5 ms, three times.
struct Sleeper {
    const char* name;
    int64_t step_ms;
};
const Sleeper kSleepers[] = {{"A", 3}, {"B", 2}, {"C", 5}};

void XBOXAPI sleeper(PVOID context) {
    const auto* s = test_support::context_object<const Sleeper>(context);
    for (int i = 0; i < 3; ++i) {
        trace(std::string(s->name) + "@" + std::to_string(virtual_ms()));
        delay_ms(s->step_ms);
    }
}

void XBOXAPI sleepers_root(PVOID) {
    std::vector<HANDLE> h;
    for (const Sleeper& s : kSleepers) h.push_back(start(test_support::routine<&sleeper>(), test_support::context_of(&s)));
    wait_all(h);
}

// ---- Scenario: priorities. The root raises itself above all, then creates L (-2), M (0) and H (2) and waits.
void XBOXAPI named(PVOID context) {
    trace(test_support::context_object<const char>(context));
}

void XBOXAPI priorities_root(PVOID) {
    set_own_priority(16);   // above the three: no preemption while it creates them
    std::vector<HANDLE> h = {start(test_support::routine<&named>(), test_support::context_of("L")), start(test_support::routine<&named>(), test_support::context_of("M")),
                             start(test_support::routine<&named>(), test_support::context_of("H"))};
    set_priority(h[0], -2);
    set_priority(h[1], 0);
    set_priority(h[2], 2);
    wait_all(h);
}

// ---- Scenario: preemption. W (priority 2) waits on an event the root (0) sets.
HANDLE g_event = 0;

void XBOXAPI event_waiter(PVOID context) {
    NtWaitForSingleObject(g_event, FALSE, nullptr);
    trace(std::string(test_support::context_object<const char>(context)) + ":woke");
}

void XBOXAPI preemption_root(PVOID) {
    CHECK(NtCreateEvent(g(&g_event), nullptr, NotificationEvent, FALSE) == STATUS_SUCCESS);
    HANDLE w = start(test_support::routine<&event_waiter>(), test_support::context_of("W"));
    set_priority(w, 2);
    delay_ms(1);   // W runs and blocks on the event
    trace("root:set");
    NtSetEvent(g_event, nullptr);   // readies W, which outranks the root: it runs before NtSetEvent returns
    trace("root:after");
    wait_all({w});
    NtClose(g_event);
}

// ---- Scenario: one signal, three waiters of equal priority: readied in kernel-thread-id order, and no preemption.
void XBOXAPI late_waiter(PVOID context) {
    const char* name = test_support::context_object<const char>(context);
    delay_ms(name[1] == '1' ? 3 : name[1] == '2' ? 2 : 1);   // W3 starts waiting first, W1 last
    NtWaitForSingleObject(g_event, FALSE, nullptr);
    trace(name);
}

void XBOXAPI id_order_root(PVOID) {
    CHECK(NtCreateEvent(g(&g_event), nullptr, NotificationEvent, FALSE) == STATUS_SUCCESS);
    std::vector<HANDLE> h = {start(test_support::routine<&late_waiter>(), test_support::context_of("W1")), start(test_support::routine<&late_waiter>(), test_support::context_of("W2")),
                             start(test_support::routine<&late_waiter>(), test_support::context_of("W3"))};
    delay_ms(10);
    trace("root:set");
    NtSetEvent(g_event, nullptr);
    trace("root:after");
    wait_all(h);
    NtClose(g_event);
}

// ---- Scenario: self-suspend and resume (CRI's server thread does this, 0x0013B30D).
HANDLE g_suspender = 0;

void XBOXAPI self_suspender(PVOID) {
    trace("S:suspend");
    NtSuspendThread(g_suspender, nullptr);
    trace("S:resumed");
}

void XBOXAPI suspend_root(PVOID) {
    g_suspender = start(test_support::routine<&self_suspender>());
    delay_ms(1);
    trace("root:resume");
    NtResumeThread(g_suspender, nullptr);   // equal priority: S is ready but the root keeps the token
    trace("root:after");
    wait_all({g_suspender});
}

// ---- Scenario: a zero-length delay yields to an equal-priority ready thread (amendment A13).
void XBOXAPI yield_root(PVOID) {
    HANDLE a = start(test_support::routine<&named>(), test_support::context_of("A"));
    trace("root:before");
    LARGE_INTEGER zero{0};
    KeDelayExecutionThread(kKernelMode, FALSE, g(&zero));
    trace("root:after");
    wait_all({a});
}

// ---- Scenario: a timeout ends exactly at its virtual deadline.
void XBOXAPI timeout_root(PVOID) {
    HANDLE never = 0;
    CHECK(NtCreateEvent(g(&never), nullptr, NotificationEvent, FALSE) == STATUS_SUCCESS);
    LARGE_INTEGER five_ms = relative_ms(5);
    const NTSTATUS status = NtWaitForSingleObject(never, FALSE, g(&five_ms));
    trace("status " + std::to_string(status) + " at " + std::to_string(detail::state().clock->now_ns()) + " ns");
    NtClose(never);
}

// ---- Scenario: a timer and its DPC expire when the clock moves, on the thread that moves it, at DISPATCH_LEVEL.
uint32_t g_dpc_thread = 0;
KIRQL g_dpc_irql = 0;

void XBOXAPI note_dpc(KDPC*, PVOID, PVOID, PVOID) {
    g_dpc_thread = detail::current_thread().unique_id;
    g_dpc_irql = detail::current_thread().kpcr[kpcr_off::Irql];
}

void XBOXAPI timer_root(PVOID) {
    KTIMER& timer = test_support::GuestBlock::current()->object<KTIMER>();
    KDPC& dpc = test_support::GuestBlock::current()->object<KDPC>();
    KeInitializeTimerEx(g(&timer), NotificationTimer);
    KeInitializeDpc(g(&dpc), test_support::routine<&note_dpc>(), 0);
    KeSetTimer(g(&timer), relative_ms(4), g(&dpc));
    const NTSTATUS status = KeWaitForSingleObject(g(&timer), 0, kKernelMode, FALSE, nullptr);
    trace("timer " + std::to_string(status) + " at " + std::to_string(virtual_ms()) + " ms, DPC on thread " +
          std::to_string(g_dpc_thread) + " at IRQL " + std::to_string(g_dpc_irql) + ", root is thread " +
          std::to_string(detail::current_thread().unique_id));
}

// ---- Scenario: I/O completes inside the call and its APC goes to the issuing thread (spec M4b-D7).
int g_apc_runs = 0;
uint32_t g_apc_thread = 0;

void XBOXAPI note_apc(PVOID, IO_STATUS_BLOCK*, ULONG) {
    ++g_apc_runs;
    g_apc_thread = detail::current_thread().unique_id;
}

void XBOXAPI io_root(PVOID) {
    XPath p("\\Device\\Harddisk0\\Partition1\\io.txt");
    HANDLE h = 0;
    IO_STATUS_BLOCK iosb{};
    CHECK(NtCreateFile(g(&h), GENERIC_READ, p.get(), g(&iosb), nullptr, 0, 0, FILE_OPEN, 0) == STATUS_SUCCESS);
    char buffer[4] = {};
    LARGE_INTEGER zero{0};
    const NTSTATUS read = NtReadFile(h, 0, test_support::routine<&note_apc>(), 0, g(&iosb), g(buffer, sizeof buffer), 4, g(&zero));
    trace("read " + std::to_string(read) + ", iosb " + std::to_string(iosb.Status));   // never STATUS_PENDING (0x103)
    LARGE_INTEGER one_ms = relative_ms(1);
    const NTSTATUS wait = KeDelayExecutionThread(kUserMode, TRUE, g(&one_ms));   // alertable: the APC is delivered
    trace("wait " + std::to_string(wait) + ", APC ran " + std::to_string(g_apc_runs) + " time(s), on the issuer: " +
          std::to_string(g_apc_thread == detail::current_thread().unique_id));
    NtClose(h);
}

// ---- Scenario: an exiting thread's pool blocks are free before the next holder runs (pre-flight P1).
uintptr_t g_exited_context = 0;

void XBOXAPI note_context(PVOID) {
    g_exited_context = uintptr_t(&detail::current_thread());   // its ThreadContext is a low-pool block
}

void XBOXAPI pool_reuse_root(PVOID) {
    HANDLE a = start(test_support::routine<&note_context>());
    NtWaitForSingleObject(a, FALSE, nullptr);   // A runs and exits; its exit readies the root, the next holder
    // First fit: a fresh kernel has no earlier free block this large, so the lowest one that fits is the context A's
    // exit freed, provided the frees came before the root ran. The handle keeps A's thread object (not its context).
    PVOID block = ExAllocatePool(ULONG(sizeof(detail::ThreadContext)));
    trace(uintptr_t(xmem::host<void>(block)) == g_exited_context ? "reused" : "not reused");
    ExFreePool(block);
    NtClose(a);
}

// ---- Scenario: a zero-length delay at DISPATCH_LEVEL is a poll, not a yield (pre-flight P5).
void XBOXAPI dispatch_poll_root(PVOID) {
    HANDLE a = start(test_support::routine<&named>(), test_support::context_of("A"));
    const KIRQL old_irql = KeRaiseIrqlToDpcLevel();
    LARGE_INTEGER zero{0};
    KeDelayExecutionThread(kKernelMode, FALSE, g(&zero));
    trace("root:at-dispatch");
    KfLowerIrql(old_irql);
    wait_all({a});
}

// ---- Scenario: a Sleep(0) poll sees a DPC that became due while it polled (pre-flight P5).
volatile bool g_polled_dpc_ran = false;

void XBOXAPI set_polled_flag(KDPC*, PVOID, PVOID, PVOID) {
    g_polled_dpc_ran = true;
}

void XBOXAPI dpc_poll_root(PVOID) {
    g_polled_dpc_ran = false;
    KTIMER& timer = test_support::GuestBlock::current()->object<KTIMER>();
    KDPC& dpc = test_support::GuestBlock::current()->object<KDPC>();
    KeInitializeTimerEx(g(&timer), NotificationTimer);
    KeInitializeDpc(g(&dpc), test_support::routine<&set_polled_flag>(), 0);
    LARGE_INTEGER one_tick{-1};   // 100 ns from now
    KeSetTimer(g(&timer), one_tick, g(&dpc));
    int polls = 0;
    while (!g_polled_dpc_ran && polls < 10) {
        KeQueryInterruptTime();   // a guest read: the clock steps 1 us, past the due time
        LARGE_INTEGER zero{0};
        KeDelayExecutionThread(kKernelMode, FALSE, g(&zero));
        ++polls;
    }
    trace("DPC after " + std::to_string(polls) + " poll(s)");
    KeCancelTimer(g(&timer));
}

// ---- Scenario: a deadlock is reported, and an outside signal (the test's main thread) ends it.
std::atomic<int> g_failures{0};
std::string g_failure;

void record_failure(const char* message) {
    std::lock_guard<std::mutex> guard(g_trace_lock);
    g_failure = message;
    ++g_failures;
}

void XBOXAPI forever_waiter(PVOID) {
    NtWaitForSingleObject(g_event, FALSE, nullptr);
    trace("X:released");
}

void XBOXAPI deadlock_root(PVOID) {
    wait_all({start(test_support::routine<&forever_waiter>())});   // X waits on an event no guest thread sets; the root waits on X
    trace("root:done");
}

// ---- Scenario: an expired wait is readied at a Sleep(0) poll (fix round 1, item 1). B sleeps 1 ms; the root polls with
// {read the clock, Sleep(0)}. Each read steps the clock 1 us, so after 1000 reads the clock is at B's deadline and the
// 1000th Sleep(0) must hand B the token. (A bare Sleep(0) spin that never reads the clock stays a livelock: nothing
// moves virtual time, so B never expires. The watchdog reports it, because yields are not progress.)
std::atomic<bool> g_expired_ran{false};

void XBOXAPI expiring_sleeper(PVOID) {
    delay_ms(1);
    g_expired_ran = true;
    trace("B:woke");
}

void XBOXAPI sleep0_poll_root(PVOID) {
    g_expired_ran = false;
    HANDLE b = start(test_support::routine<&expiring_sleeper>());
    LARGE_INTEGER zero{0};
    KeDelayExecutionThread(kKernelMode, FALSE, g(&zero));   // B runs and blocks on its 1 ms delay; the clock is still 0
    int polls = 0;
    while (!g_expired_ran && polls < 2000) {
        KeQueryInterruptTime();
        KeDelayExecutionThread(kKernelMode, FALSE, g(&zero));
        ++polls;
    }
    trace("polls " + std::to_string(polls));
    wait_all({b});
}

// ---- Scenario: an expired priority-2 sleeper runs before a priority-0 thread that is ready (fix round 1, item 1).
void XBOXAPI high_sleeper(PVOID) {
    trace("H:start");
    delay_ms(1);
    trace("H:woke");
}

void XBOXAPI clock_burner(PVOID) {
    trace("L1:start");
    for (int i = 0; i < 1000; ++i) KeQueryInterruptTime();   // 1000 reads: the clock reaches H's deadline
    LARGE_INTEGER zero{0};
    KeDelayExecutionThread(kKernelMode, FALSE, g(&zero));
    trace("L1:done");
}

void XBOXAPI expired_priority_root(PVOID) {
    set_own_priority(16);
    std::vector<HANDLE> h = {start(test_support::routine<&high_sleeper>()), start(test_support::routine<&clock_burner>()), start(test_support::routine<&named>(), test_support::context_of("L2"))};
    set_priority(h[0], 2);
    set_priority(h[1], 0);
    set_priority(h[2], 0);
    wait_all(h);
}

// ---- Scenario: an expired wait is readied at a preemption point (fix round 1, item 1).
void XBOXAPI expired_preempt_root(PVOID) {
    g_expired_ran = false;
    HANDLE h = start(test_support::routine<&expiring_sleeper>());
    set_priority(h, 2);
    LARGE_INTEGER zero{0};
    KeDelayExecutionThread(kKernelMode, FALSE, g(&zero));   // the sleeper (2) runs and blocks on its 1 ms delay
    for (int i = 0; i < 1000; ++i) KeQueryInterruptTime();
    HANDLE unrelated = 0;
    NtCreateEvent(g(&unrelated), nullptr, NotificationEvent, FALSE);
    NtSetEvent(unrelated, nullptr);   // a preemption point: the expired sleeper outranks the root
    trace("root:after");
    NtClose(unrelated);
    wait_all({h});
}

// ---- Scenarios: periodic timers (fix round 1, item 2). The timer's DPC arms the timer again, 1 ms later.
KTIMER* g_timer = nullptr;   // in each scenario's guest memory (run_scenario)
KDPC* g_dpc = nullptr;
uint64_t g_dpc_clock_after_read = 0;

void XBOXAPI rearm_timer(KDPC*, PVOID, PVOID, PVOID) {
    KeSetTimer(g(g_timer), relative_ms(1), g(g_dpc));
}

void start_periodic_timer() {
    KeInitializeTimerEx(g(g_timer), NotificationTimer);
    KeInitializeDpc(g(g_dpc), test_support::routine<&rearm_timer>(), 0);
    KeSetTimer(g(g_timer), relative_ms(1), g(g_dpc));
}

void XBOXAPI periodic_deadlock_root(PVOID) {
    start_periodic_timer();
    NtWaitForSingleObject(g_event, FALSE, nullptr);
    KeCancelTimer(g(g_timer));
    trace("root:released");
}

void XBOXAPI exit_with_timer_root(PVOID) {
    start_periodic_timer();
    trace("root:exiting");
}

// ---- Scenario: an exiting thread still holds the token while it runs due timers and DPCs, so a clock read in a DPC
// steps the clock (fix round 1, item 2). The root sleeps 100 ms; X arms a 5 ms timer whose DPC reads the clock, then ends.
void XBOXAPI read_clock_dpc(KDPC*, PVOID, PVOID, PVOID) {
    KeQueryInterruptTime();
    g_dpc_clock_after_read = detail::state().clock->now_ns();
}

void XBOXAPI timer_then_exit(PVOID) {
    KeInitializeTimerEx(g(g_timer), NotificationTimer);
    KeInitializeDpc(g(g_dpc), test_support::routine<&read_clock_dpc>(), 0);
    KeSetTimer(g(g_timer), relative_ms(5), g(g_dpc));
}

void XBOXAPI exit_dpc_root(PVOID) {
    g_dpc_clock_after_read = 0;
    HANDLE x = start(test_support::routine<&timer_then_exit>());
    delay_ms(100);
    trace("DPC saw " + std::to_string(g_dpc_clock_after_read) + " ns");
    trace("root@" + std::to_string(virtual_ms()));
    NtClose(x);
}

// ---- Scenarios: CreateSuspended, resume and preemption points (fix round 1, item 3).
void XBOXAPI suspended_root(PVOID) {
    HANDLE s = start(test_support::routine<&named>(), test_support::context_of("S"), /*suspended=*/true);
    delay_ms(1);   // S is Suspended, not Ready: it must not run now
    trace("root:slept");
    NtResumeThread(s, nullptr);   // an unstarted thread's first resume; equal priority does not preempt
    trace("root:after");
    wait_all({s});
}

void XBOXAPI resume_preempts_root(PVOID) {
    HANDLE s = start(test_support::routine<&named>(), test_support::context_of("S"), /*suspended=*/true);
    set_priority(s, 2);
    trace("root:resume");
    NtResumeThread(s, nullptr);   // S outranks the root: it runs before NtResumeThread returns
    trace("root:after");
    wait_all({s});
}

void XBOXAPI suspend_before_start_root(PVOID) {
    HANDLE s = start(test_support::routine<&named>(), test_support::context_of("S"));
    ULONG previous = 99;
    CHECK(NtSuspendThread(s, g(&previous)) == STATUS_SUCCESS);   // S is Ready but has not started: it becomes Suspended
    CHECK(previous == 0);
    delay_ms(1);
    trace("root:slept");
    NtResumeThread(s, nullptr);
    trace("root:after");
    wait_all({s});
}

KEVENT* g_kevent = nullptr;   // in each scenario's guest memory (run_scenario)

void XBOXAPI kevent_waiter(PVOID) {
    KeWaitForSingleObject(g(g_kevent), 0, kKernelMode, FALSE, nullptr);
    trace("W:woke");
}

void XBOXAPI ke_set_event_root(PVOID) {
    detail::init_dispatcher_header(g_kevent->Header, EventNotificationObject, sizeof(KEVENT) / 4, 0);
    HANDLE w = start(test_support::routine<&kevent_waiter>());
    set_priority(w, 2);
    delay_ms(1);   // W runs and blocks on the event
    trace("root:set");
    KeSetEvent(g(g_kevent), 0, FALSE);
    trace("root:after");
    wait_all({w});
}

RTL_CRITICAL_SECTION* g_section = nullptr;   // in each scenario's guest memory (run_scenario)

void XBOXAPI section_waiter(PVOID) {
    RtlEnterCriticalSection(g(g_section));   // owned by the root: waits
    trace("W:got");
    RtlLeaveCriticalSection(g(g_section));
}

void XBOXAPI critical_section_root(PVOID) {
    RtlInitializeCriticalSection(g(g_section));
    RtlEnterCriticalSection(g(g_section));
    HANDLE w = start(test_support::routine<&section_waiter>());
    set_priority(w, 2);
    delay_ms(1);   // W runs and waits for the section
    trace("root:leave");
    RtlLeaveCriticalSection(g(g_section));   // readies W, which outranks the root
    trace("root:after");
    wait_all({w});
}

void XBOXAPI create_preempts_root(PVOID) {
    set_own_priority(-2);
    HANDLE n = start(test_support::routine<&named>(), test_support::context_of("N"));   // N (0) outranks the root (-2): it runs before this returns
    trace("root:after-create");
    wait_all({n});
}

// The unbind hook is the only place a test can slow the gap between an exiting thread's two halves (pre-flight P1).
void slow_unbind(void* kpcr) {
    if (!kpcr) xplat_sleep_ns(20'000'000);
}

}  // namespace

TEST_CASE("delays end in virtual-time order and equal deadlines wake in id order, the same on 50 runs (spec M4b-D5)") {
    // By hand: everyone traces at 0 in creation order, then the clock jumps from deadline to deadline: B at 2, A at
    // 3, B at 4, C at 5, A at 6 (B's last delay also ends at 6: B is readied after A and ends without tracing), C at 10.
    const std::vector<std::string> expected = {"A@0", "B@0", "C@0", "B@2", "A@3", "B@4", "C@5", "A@6", "C@10"};
    for (int run = 0; run < 50; ++run) {
        INFO("run ", run);
        REQUIRE(run_scenario(test_support::routine<&sleepers_root>()) == expected);
    }
}

TEST_CASE("the next holder is the ready thread with the highest priority, whatever order they became ready in") {
    const std::vector<std::string> expected = {"H", "M", "L"};
    for (int run = 0; run < 50; ++run) {
        INFO("run ", run);
        REQUIRE(run_scenario(test_support::routine<&priorities_root>()) == expected);
    }
}

TEST_CASE("readying a higher-priority thread hands it the token at once (amendment A6)") {
    const std::vector<std::string> expected = {"root:set", "W:woke", "root:after"};
    for (int run = 0; run < 50; ++run) {
        INFO("run ", run);
        REQUIRE(run_scenario(test_support::routine<&preemption_root>()) == expected);
    }
}

TEST_CASE("one signal readies its waiters in kernel-thread-id order, and an equal priority does not preempt") {
    const std::vector<std::string> expected = {"root:set", "root:after", "W1", "W2", "W3"};
    for (int run = 0; run < 50; ++run) {
        INFO("run ", run);
        REQUIRE(run_scenario(test_support::routine<&id_order_root>()) == expected);
    }
}

TEST_CASE("a thread that suspends itself gives up the token until NtResumeThread readies it") {
    const std::vector<std::string> expected = {"S:suspend", "root:resume", "root:after", "S:resumed"};
    for (int run = 0; run < 50; ++run) {
        INFO("run ", run);
        REQUIRE(run_scenario(test_support::routine<&suspend_root>()) == expected);
    }
}

TEST_CASE("a zero-length delay yields to an equal-priority ready thread (amendment A13)") {
    const std::vector<std::string> expected = {"root:before", "A", "root:after"};
    for (int run = 0; run < 50; ++run) {
        INFO("run ", run);
        REQUIRE(run_scenario(test_support::routine<&yield_root>()) == expected);
    }
}

TEST_CASE("an exiting thread frees its pool blocks before the next holder runs (pre-flight P1)") {
    for (int run = 0; run < 50; ++run) {
        INFO("run ", run);
        // The 20 ms gap between the two exit halves would let a root that was handed the token early allocate first.
        REQUIRE(run_scenario(test_support::routine<&pool_reuse_root>(), HostHooks{&slow_unbind}) == std::vector<std::string>{"reused"});
    }
}

TEST_CASE("a zero-length delay at DISPATCH_LEVEL does not yield (pre-flight P5)") {
    // Without the IRQL rule A would run inside the delay, while the root holds the dispatch lock.
    const std::vector<std::string> expected = {"root:at-dispatch", "A"};
    for (int run = 0; run < 50; ++run) {
        INFO("run ", run);
        REQUIRE(run_scenario(test_support::routine<&dispatch_poll_root>()) == expected);
    }
}

TEST_CASE("a Sleep(0) poll runs the timers that are due before it yields (pre-flight P5)") {
    CHECK(run_scenario(test_support::routine<&dpc_poll_root>()) == std::vector<std::string>{"DPC after 1 poll(s)"});
}

TEST_CASE("a wait times out exactly at its virtual deadline, with no host wait") {
    const uint64_t start = xplat_monotonic_ns();
    // STATUS_TIMEOUT is 0x102 = 258. Nothing read the clock through a guest read, so it is exactly 5 ms.
    CHECK(run_scenario(test_support::routine<&timeout_root>()) == std::vector<std::string>{"status 258 at 5000000 ns"});
    CHECK(xplat_monotonic_ns() - start < 2'000'000'000ull);   // virtual milliseconds, not host ones (generous bound)
}

TEST_CASE("an expired timer's DPC runs on the thread that moves the clock, at DISPATCH_LEVEL (spec M4b-D5)") {
    // The root is the only guest thread, so it moves the clock to the timer's due time and runs the DPC itself.
    const std::vector<std::string> trace_lines = run_scenario(test_support::routine<&timer_root>());
    REQUIRE(trace_lines.size() == 1);
    // STATUS_WAIT_0 = 0; DISPATCH_LEVEL = 2; the root is the first guest thread of the kernel, id 4.
    CHECK(trace_lines[0] == "timer 0 at 4 ms, DPC on thread 4 at IRQL 2, root is thread 4");
}

TEST_CASE("I/O completes inside the call and its APC is delivered to the issuing thread (spec M4b-D7)") {
    g_apc_runs = 0;
    std::vector<std::string> lines;
    {
        std::lock_guard<std::mutex> guard(g_trace_lock);
        g_trace.clear();
    }
    // Its own fixture rather than run_scenario's: the file must be in the fixture's userdata before the thread opens it.
    KernelFixture f({}, /*deterministic=*/true);
    allocate_shared_objects(f);
    write_host_file(f.root / "userdata" / "hdd" / "io.txt", "data");
    HANDLE h = start(test_support::routine<&io_root>());
    LARGE_INTEGER ten_seconds = relative_ms(10'000);
    REQUIRE(NtWaitForSingleObject(h, FALSE, g(&ten_seconds)) == STATUS_WAIT_0);
    NtClose(h);
    {
        std::lock_guard<std::mutex> guard(g_trace_lock);
        lines = g_trace;
    }
    // STATUS_SUCCESS = 0; STATUS_USER_APC = 0xC0 = 192.
    CHECK(lines == std::vector<std::string>{"read 0, iosb 0", "wait 192, APC ran 1 time(s), on the issuer: 1"});
}

TEST_CASE("a deadlock is reported with every thread's state, and an outside signal ends it (amendment A11)") {
    g_failures = 0;
    {
        std::lock_guard<std::mutex> guard(g_trace_lock);
        g_trace.clear();
        g_failure.clear();
    }
    KernelFixture f(HostHooks{nullptr, &capture_log, &record_failure}, /*deterministic=*/true);
    allocate_shared_objects(f);
    REQUIRE(NtCreateEvent(g(&g_event), nullptr, NotificationEvent, FALSE) == STATUS_SUCCESS);
    // Pre-flight P16: whatever fails below, the event is set before ~Kernel waits for the parked guest threads, so a
    // failure fails the test instead of hanging the binary. Only CHECKs come before the release.
    struct ReleaseOnExit {
        ~ReleaseOnExit() {
            if (g_event) NtSetEvent(g_event, nullptr);
        }
    } release_on_exit;
    HANDLE root = start(test_support::routine<&deadlock_root>());
    for (int i = 0; i < 500 && g_failures == 0; ++i) xplat_sleep_ns(10'000'000);   // up to 5 s of host time
    CHECK(g_failures == 1);
    {
        std::lock_guard<std::mutex> guard(g_trace_lock);
        CHECK(g_failure.rfind("lockstep: deadlock", 0) == 0);
        CHECK(g_failure.find("thread 4 blocked (no deadline)") != std::string::npos);   // the root
        CHECK(g_failure.find("thread 8 blocked (no deadline)") != std::string::npos);   // X
    }
    const std::optional<LockstepProgress> idle = f.kernel->lockstep_progress();
    CHECK(idle.has_value());
    if (idle) CHECK_FALSE(idle->has_holder);
    NtSetEvent(g_event, nullptr);   // the main thread is outside the token; X takes the idle token
    LARGE_INTEGER ten_seconds = relative_ms(10'000);
    CHECK(NtWaitForSingleObject(root, FALSE, g(&ten_seconds)) == STATUS_WAIT_0);
    NtClose(root);
    NtClose(g_event);
    g_event = 0;
    std::lock_guard<std::mutex> guard(g_trace_lock);
    CHECK(g_trace == std::vector<std::string>{"X:released", "root:done"});
}

TEST_CASE("only the token holder's clock reads step the clock; progress counts hand-offs (amendments A5, A2)") {
    KernelFixture f({}, /*deterministic=*/true);
    allocate_shared_objects(f);
    HANDLE h = start(test_support::routine<&named>(), test_support::context_of("only"));
    LARGE_INTEGER ten_seconds = relative_ms(10'000);
    REQUIRE(NtWaitForSingleObject(h, FALSE, g(&ten_seconds)) == STATUS_WAIT_0);
    NtClose(h);
    // Every guest thread has ended: the main thread reads, and the clock does not move.
    const uint64_t a = KeQueryInterruptTime();
    const uint64_t b = KeQueryInterruptTime();
    CHECK(a == b);
    const std::optional<LockstepProgress> p = f.kernel->lockstep_progress();
    REQUIRE(p.has_value());
    CHECK(p->progress >= 1);   // at least the hand-off to the thread
    CHECK(p->handoffs >= 1);
    REQUIRE(token_handoffs().has_value());
    CHECK(*token_handoffs() == p->handoffs);
    CHECK_FALSE(p->has_holder);
}

TEST_CASE("in normal mode there is no run token") {
    KernelFixture f;
    CHECK(detail::state().token == nullptr);
    CHECK_FALSE(f.kernel->lockstep_progress().has_value());
    CHECK_FALSE(token_handoffs().has_value());
}

TEST_CASE("a Sleep(0) poll that reads the clock readies a wait whose deadline has passed (fix round 1, item 1)") {
    // By hand: B's deadline is 1 ms = 1000 reads of 1 us. After the 1000th read the clock is at the deadline, so the
    // 1000th Sleep(0) hands B the token.
    const std::vector<std::string> expected = {"B:woke", "polls 1000"};
    for (int run = 0; run < 50; ++run) {
        INFO("run ", run);
        REQUIRE(run_scenario(test_support::routine<&sleep0_poll_root>()) == expected);
    }
}

TEST_CASE("an expired high-priority sleeper runs before a lower-priority ready thread (fix round 1, item 1)") {
    const std::vector<std::string> expected = {"H:start", "L1:start", "H:woke", "L2", "L1:done"};
    for (int run = 0; run < 50; ++run) {
        INFO("run ", run);
        REQUIRE(run_scenario(test_support::routine<&expired_priority_root>()) == expected);
    }
}

TEST_CASE("an expired wait is readied at a preemption point (fix round 1, item 1)") {
    const std::vector<std::string> expected = {"B:woke", "root:after"};
    for (int run = 0; run < 50; ++run) {
        INFO("run ", run);
        REQUIRE(run_scenario(test_support::routine<&expired_preempt_root>()) == expected);
    }
}

TEST_CASE("a periodic timer cannot hide a deadlock: 10 virtual seconds without a ready thread report it (A2, A11)") {
    g_failures = 0;
    {
        std::lock_guard<std::mutex> guard(g_trace_lock);
        g_trace.clear();
        g_failure.clear();
    }
    KernelFixture f(HostHooks{nullptr, &capture_log, &record_failure}, /*deterministic=*/true);
    allocate_shared_objects(f);
    REQUIRE(NtCreateEvent(g(&g_event), nullptr, NotificationEvent, FALSE) == STATUS_SUCCESS);
    struct ReleaseOnExit {
        ~ReleaseOnExit() {
            if (g_event) NtSetEvent(g_event, nullptr);
        }
    } release_on_exit;
    HANDLE root = start(test_support::routine<&periodic_deadlock_root>());
    for (int i = 0; i < 500 && g_failures == 0; ++i) xplat_sleep_ns(10'000'000);   // up to 5 s of host time
    CHECK(g_failures == 1);
    {
        std::lock_guard<std::mutex> guard(g_trace_lock);
        CHECK(g_failure.rfind("lockstep: deadlock", 0) == 0);
        CHECK(g_failure.find("thread 4 blocked (no deadline)") != std::string::npos);
    }
    // The timer fires every 1 ms; the span of timer-only clock moves reaches 10 s at exactly the 10000th expiry.
    CHECK(f.kernel->virtual_time_ns() == std::optional<uint64_t>(10'000'000'000ull));
    NtSetEvent(g_event, nullptr);   // the main thread is outside the token; the root takes the idle token
    LARGE_INTEGER ten_seconds = relative_ms(10'000);
    CHECK(NtWaitForSingleObject(root, FALSE, g(&ten_seconds)) == STATUS_WAIT_0);
    NtClose(root);
    NtClose(g_event);
    g_event = 0;
    std::lock_guard<std::mutex> guard(g_trace_lock);
    CHECK(g_trace == std::vector<std::string>{"root:released"});
}

TEST_CASE("the last thread's exit ends even when a periodic timer is armed, without moving the clock (A11)") {
    g_failures = 0;
    {
        std::lock_guard<std::mutex> guard(g_trace_lock);
        g_trace.clear();
    }
    KernelFixture f(HostHooks{nullptr, &capture_log, &record_failure}, /*deterministic=*/true);
    allocate_shared_objects(f);
    HANDLE root = start(test_support::routine<&exit_with_timer_root>());
    NtClose(root);
    // guest_thread_exited is the exiting thread's last access, so everything it did to the clock is visible after it.
    const std::optional<ExitReason> exited = f.kernel->wait_for_exit_for(10'000'000'000ull);
    REQUIRE(exited.has_value());
    CHECK(*exited == ExitReason::AllThreadsExited);
    CHECK(f.kernel->virtual_time_ns() == std::optional<uint64_t>(0));
    CHECK(g_failures == 0);
}

TEST_CASE("an exiting thread holds the token while it runs DPCs, so a clock read there steps the clock (fix round 1)") {
    // The DPC fires at 5 ms on X's host thread and reads the clock: 5 ms + 1 us afterwards. The root's 100 ms delay ends
    // at exactly 100 ms.
    const std::vector<std::string> expected = {"DPC saw 5001000 ns", "root@100"};
    for (int run = 0; run < 50; ++run) {
        INFO("run ", run);
        REQUIRE(run_scenario(test_support::routine<&exit_dpc_root>()) == expected);
    }
}

TEST_CASE("a thread created suspended stays out of the order until NtResumeThread (fix round 1)") {
    const std::vector<std::string> expected = {"root:slept", "root:after", "S"};
    for (int run = 0; run < 50; ++run) {
        INFO("run ", run);
        REQUIRE(run_scenario(test_support::routine<&suspended_root>()) == expected);
    }
}

TEST_CASE("NtResumeThread of a higher-priority thread created suspended preempts the caller (fix round 1)") {
    const std::vector<std::string> expected = {"root:resume", "S", "root:after"};
    for (int run = 0; run < 50; ++run) {
        INFO("run ", run);
        REQUIRE(run_scenario(test_support::routine<&resume_preempts_root>()) == expected);
    }
}

TEST_CASE("NtSuspendThread of a thread that has not started takes it out of the order (fix round 1)") {
    const std::vector<std::string> expected = {"root:slept", "root:after", "S"};
    for (int run = 0; run < 50; ++run) {
        INFO("run ", run);
        REQUIRE(run_scenario(test_support::routine<&suspend_before_start_root>()) == expected);
    }
}

TEST_CASE("KeSetEvent is a preemption point (amendment A6)") {
    const std::vector<std::string> expected = {"root:set", "W:woke", "root:after"};
    for (int run = 0; run < 50; ++run) {
        INFO("run ", run);
        REQUIRE(run_scenario(test_support::routine<&ke_set_event_root>()) == expected);
    }
}

TEST_CASE("RtlLeaveCriticalSection is a preemption point when it wakes a higher-priority waiter (amendment A6)") {
    const std::vector<std::string> expected = {"root:leave", "W:got", "root:after"};
    for (int run = 0; run < 50; ++run) {
        INFO("run ", run);
        REQUIRE(run_scenario(test_support::routine<&critical_section_root>()) == expected);
    }
}

TEST_CASE("PsCreateSystemThreadEx is a preemption point (amendment A6)") {
    const std::vector<std::string> expected = {"N", "root:after-create"};
    for (int run = 0; run < 50; ++run) {
        INFO("run ", run);
        REQUIRE(run_scenario(test_support::routine<&create_preempts_root>()) == expected);
    }
}
