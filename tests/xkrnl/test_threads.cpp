#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/kpcr.h>
#include <xkrnl/latency.h>
#include <xkrnl/status.h>
#include <xplat/xplat.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "kernel_fixture.h"
#include "kernel_state.h"

using namespace xkrnl;

namespace {

std::atomic<int> g_runs{0};
std::atomic<uintptr_t> g_context{0};
std::atomic<uint32_t> g_unique_thread{0};

void XBOXAPI record_run(PVOID context) {
    g_context = uintptr_t(context);
    uint32_t id = 0;
    std::memcpy(&id, detail::current_thread().kthread + kthread_off::UniqueThread, 4);
    g_unique_thread = id;
    ++g_runs;
}

// Stands in for XAPI's thread startup (0x00147EBB): calls the routine, then ends the thread with
// PsTerminateSystemThread, which never returns.
void XBOXAPI fake_xapi_startup(PKSTART_ROUTINE routine, PVOID context) {
    const uint32_t argument = context;
    call_routine(routine, &argument, 1);
    PsTerminateSystemThread(0x1234);
}

// A start routine that raises to DISPATCH_LEVEL (taking the dispatch lock) and returns without lowering.
void XBOXAPI raise_and_return(PVOID) {
    KeRaiseIrqlToDpcLevel();
}

xmem::GuestPtr<OBJECT_TYPE> thread_type(KernelFixture& f) {
    return xmem::GuestPtr<OBJECT_TYPE>::from(static_cast<OBJECT_TYPE*>(f.kernel->data_export(259)));   // PsThreadObjectType
}

// The event that report_start_then_wait (below) blocks on; tests create and set it.
HANDLE g_release_event = 0;

// Lets a guest thread that waits on g_release_event (and may still be suspended) run to its end, either when the
// test releases it on purpose or when a failed REQUIRE unwinds the test. ~Kernel waits for guest threads, so a
// thread left blocked by a failed check would hang the whole suite instead of failing the test.
struct ThreadReleaser {
    HANDLE thread;
    HANDLE release_event;   // set on release; null for a thread that does not wait on an event
    bool armed = true;
    explicit ThreadReleaser(HANDLE t, HANDLE event = g_release_event) : thread(t), release_event(event) {}
    ThreadReleaser(const ThreadReleaser&) = delete;
    ThreadReleaser& operator=(const ThreadReleaser&) = delete;
    ~ThreadReleaser() { release(); }
    void release() {
        if (!armed) return;
        armed = false;
        if (release_event != 0) NtSetEvent(release_event, nullptr);
        // Resume until the suspend count is zero. Resuming a thread that is not suspended reports 0. The count
        // cannot exceed 0x7F (the NT limit), which bounds the loop even if a resume stops lowering it.
        ULONG previous = 0;
        for (int i = 0; i < 0x7F && NtResumeThread(thread, g(&previous)) == STATUS_SUCCESS && previous > 0; ++i) {}
    }
};

struct LogCapture {
    static std::string& text() {
        static std::string s;
        return s;
    }
    static void hook(LogLevel level, const char* message) {
        if (level == LogLevel::Error) {
            text() += message;
            text() += '\n';
        }
    }
};

}  // namespace

TEST_CASE("PsCreateSystemThreadEx runs StartRoutine through SystemRoutine, and the thread object signals on exit") {
    KernelFixture f;
    g_runs = 0;
    HANDLE thread = 0;
    HANDLE id = 0;
    int& marker = f.block.object<int>();
    REQUIRE(PsCreateSystemThreadEx(g(&thread), 0, 0x10000, 0x14, g(&id), test_support::routine<&record_run>(),
                                   test_support::GuestBlock::addr(&marker), FALSE, FALSE,
                                   test_support::routine<&fake_xapi_startup>()) == STATUS_SUCCESS);
    CHECK(id != 0);
    CHECK(id % 4 == 0);
    LARGE_INTEGER five_seconds = relative_ms(5000);
    REQUIRE(NtWaitForSingleObject(thread, FALSE, g(&five_seconds)) == STATUS_WAIT_0);
    CHECK(g_runs == 1);
    CHECK(g_context == test_support::GuestBlock::addr(&marker));
    CHECK(g_unique_thread == id);   // ETHREAD.UniqueThread is the id the caller got back

    // The thread is gone, but its object lives on while the handle is open.
    PVOID body = 0;
    REQUIRE(ObReferenceObjectByHandle(thread, thread_type(f), g(&body)) == STATUS_SUCCESS);
    CHECK(xmem::host<DISPATCHER_HEADER>(body)->Type == ThreadObject);
    CHECK(xmem::host<DISPATCHER_HEADER>(body)->SignalState == 1);
    ObfDereferenceObject(body);
    CHECK(NtClose(thread) == STATUS_SUCCESS);
}

TEST_CASE("without a SystemRoutine the StartRoutine runs directly, and returning ends the thread") {
    KernelFixture f;
    g_runs = 0;
    HANDLE thread = 0;
    REQUIRE(PsCreateSystemThreadEx(g(&thread), 0, 0, 0, nullptr, test_support::routine<&record_run>(), 0, FALSE, FALSE, 0) ==
            STATUS_SUCCESS);
    LARGE_INTEGER five_seconds = relative_ms(5000);
    REQUIRE(NtWaitForSingleObject(thread, FALSE, g(&five_seconds)) == STATUS_WAIT_0);
    CHECK(g_runs == 1);
    NtClose(thread);
}

TEST_CASE("a suspended thread starts when its suspend count reaches zero (spec M2 §4.3)") {
    KernelFixture f;
    g_runs = 0;
    HANDLE thread = 0;
    REQUIRE(PsCreateSystemThreadEx(g(&thread), 0, 0, 0, nullptr, test_support::routine<&record_run>(), 0, TRUE, FALSE, 0) ==
            STATUS_SUCCESS);
    ThreadReleaser releaser(thread, 0);   // no event: it only has to be resumed if a check below fails
    xplat_sleep_ns(50'000'000);
    CHECK(g_runs == 0);
    ULONG previous = 99;
    CHECK(NtSuspendThread(thread, g(&previous)) == STATUS_SUCCESS);   // not started yet: the count goes up
    CHECK(previous == 1);
    CHECK(NtResumeThread(thread, g(&previous)) == STATUS_SUCCESS);
    CHECK(previous == 2);
    xplat_sleep_ns(50'000'000);
    CHECK(g_runs == 0);   // still suspended once
    CHECK(NtResumeThread(thread, g(&previous)) == STATUS_SUCCESS);
    CHECK(previous == 1);
    LARGE_INTEGER five_seconds = relative_ms(5000);
    REQUIRE(NtWaitForSingleObject(thread, FALSE, g(&five_seconds)) == STATUS_WAIT_0);
    CHECK(g_runs == 1);
    NtClose(thread);
}

TEST_CASE("NtCurrentThread and the priority calls work on the calling thread") {
    KernelFixture f;
    PVOID self = 0;
    REQUIRE(ObReferenceObjectByHandle(detail::current_thread_handle(), thread_type(f), g(&self)) == STATUS_SUCCESS);
    CHECK(self == xmem::guest(detail::current_thread().kthread));
    CHECK(KeSetBasePriorityThread(self, 2) == 0);   // THREAD_PRIORITY_HIGHEST
    CHECK(KeQueryBasePriorityThread(self) == 2);
    CHECK(KeSetBasePriorityThread(self, 0) == 2);
    CHECK(KeSetDisableBoostThread(self, 1) == 0);
    CHECK(KeSetDisableBoostThread(self, 0) == 1);
    ObfDereferenceObject(self);
}

TEST_CASE("a guest thread that exits at DISPATCH_LEVEL is lowered, so the dispatch lock is released") {
    LogCapture::text().clear();
    HostHooks hooks;
    hooks.log = &LogCapture::hook;
    KernelFixture f(hooks);
    HANDLE thread = 0;
    REQUIRE(PsCreateSystemThreadEx(g(&thread), 0, 0, 0, nullptr, test_support::routine<&raise_and_return>(), 0, FALSE, FALSE, 0) ==
            STATUS_SUCCESS);
    LARGE_INTEGER five_seconds = relative_ms(5000);
    REQUIRE(NtWaitForSingleObject(thread, FALSE, g(&five_seconds)) == STATUS_WAIT_0);
    // The exit path lowers the IRQL before it signals the thread object, so the dispatch lock is free by now.
    // If it were not, raising below would block forever (the test would hang).
    const KIRQL old = KeRaiseIrqlToDpcLevel();
    CHECK(old == 0);
    KfLowerIrql(old);
    CHECK(LogCapture::text().find("exited at IRQL 2") != std::string::npos);
    NtClose(thread);
}

TEST_CASE("ThreadManager::find stops returning a thread once it has ended") {
    KernelFixture f;
    HANDLE thread = 0;
    REQUIRE(PsCreateSystemThreadEx(g(&thread), 0, 0, 0, nullptr, test_support::routine<&record_run>(), 0, FALSE, FALSE, 0) ==
            STATUS_SUCCESS);
    PVOID body = 0;
    REQUIRE(ObReferenceObjectByHandle(thread, thread_type(f), g(&body)) == STATUS_SUCCESS);
    LARGE_INTEGER five_seconds = relative_ms(5000);
    REQUIRE(NtWaitForSingleObject(thread, FALSE, g(&five_seconds)) == STATUS_WAIT_0);
    detail::state().dispatcher.lock();   // find() is used under the dispatcher lock (see ps_thread.cpp)
    CHECK(detail::state().threads.find(xmem::host<const void>(body)) == nullptr);
    detail::state().dispatcher.unlock();
    CHECK(KeQueryBasePriorityThread(body) == 0);   // an ended thread reads as 0 instead of crashing
    ObfDereferenceObject(body);
    NtClose(thread);
}

namespace {

// A start routine for the tests below: reports what the thread saw at its start, then waits for the test to let it end.
std::atomic<bool> g_started{false};
std::atomic<bool> g_pending_seen{true};
std::atomic<int> g_priority_seen{-1};

void XBOXAPI report_start_then_wait(PVOID) {
    detail::ThreadContext& self = detail::current_thread();
    // Passing the start gate clears the pending flag after applying the priority to this host thread.
    g_pending_seen = self.priority_pending;
    g_priority_seen = int(KeQueryBasePriorityThread(xmem::guest(self.kthread)));
    g_started = true;
    NtWaitForSingleObject(g_release_event, FALSE, nullptr);
}

void wait_until(const std::atomic<bool>& flag) {
    for (int i = 0; i < 5000 && !flag; ++i) xplat_sleep_ns(1'000'000);
    REQUIRE(flag);
}

std::atomic<bool> g_slow_routine_done{false};

void XBOXAPI slow_sleeping_routine(PVOID) {
    xplat_sleep_ns(100'000'000);
    g_slow_routine_done = true;
}

PVOID thread_body(HANDLE thread, KernelFixture& f) {
    PVOID body = 0;
    REQUIRE(ObReferenceObjectByHandle(thread, thread_type(f), g(&body)) == STATUS_SUCCESS);
    return body;
}

}  // namespace

TEST_CASE("suspending another running thread returns STATUS_NOT_IMPLEMENTED (cross-thread suspension is deferred)") {
    KernelFixture f;
    g_started = false;
    REQUIRE(NtCreateEvent(g(&g_release_event), nullptr, NotificationEvent, FALSE) == STATUS_SUCCESS);
    HANDLE thread = 0;
    REQUIRE(PsCreateSystemThreadEx(g(&thread), 0, 0, 0, nullptr, test_support::routine<&report_start_then_wait>(), 0, FALSE, FALSE,
                                   0) == STATUS_SUCCESS);
    ThreadReleaser releaser(thread);   // declared right after the thread exists: no REQUIRE below can strand it
    wait_until(g_started);
    ULONG previous = 99;
    CHECK(NtSuspendThread(thread, g(&previous)) == STATUS_NOT_IMPLEMENTED);
    CHECK(previous == 99);   // untouched on failure
    // NtResumeThread on a thread that is not suspended reports 0 and changes nothing.
    CHECK(NtResumeThread(thread, g(&previous)) == STATUS_SUCCESS);
    CHECK(previous == 0);
    releaser.release();
    LARGE_INTEGER five_seconds = relative_ms(5000);
    REQUIRE(NtWaitForSingleObject(thread, FALSE, g(&five_seconds)) == STATUS_WAIT_0);
    NtClose(thread);
    NtClose(g_release_event);
}

namespace {

// Self-suspend (the CRI server thread's SuspendThread(self) at 0x0013B30D): 0 = not started, 1 = about to suspend,
// 2 = back from the suspend.
std::atomic<int> g_self_suspend_phase{0};
std::atomic<ULONG> g_self_suspend_previous{99};
std::atomic<NTSTATUS> g_self_suspend_status{-1};

void XBOXAPI suspend_self_once(PVOID) {
    g_self_suspend_phase = 1;
    ULONG previous = 99;
    g_self_suspend_status = NtSuspendThread(detail::current_thread_handle(), g(&previous));
    g_self_suspend_previous = previous;
    g_self_suspend_phase = 2;
}

void wait_for_phase(int phase) {
    for (int i = 0; i < 5000 && g_self_suspend_phase < phase; ++i) xplat_sleep_ns(1'000'000);
    REQUIRE(g_self_suspend_phase >= phase);
}

}  // namespace

TEST_CASE("a thread that suspends itself blocks until another thread resumes it (CRI server loop, 0x0013B30D)") {
    KernelFixture f;
    g_self_suspend_phase = 0;
    g_self_suspend_previous = 99;
    g_self_suspend_status = -1;
    HANDLE thread = 0;
    REQUIRE(PsCreateSystemThreadEx(g(&thread), 0, 0, 0, nullptr, test_support::routine<&suspend_self_once>(), 0, FALSE, FALSE, 0) ==
            STATUS_SUCCESS);
    ThreadReleaser releaser(thread, 0);   // a failed REQUIRE below must still resume the thread
    wait_for_phase(1);
    xplat_sleep_ns(100'000'000);
    CHECK(g_self_suspend_phase == 1);   // blocked inside NtSuspendThread
    // The dispatcher lock is free while it is blocked: these calls take it.
    ULONG previous = 99;
    CHECK(NtResumeThread(thread, g(&previous)) == STATUS_SUCCESS);
    CHECK(previous == 1);               // the self-suspend counted once
    wait_for_phase(2);
    CHECK(g_self_suspend_status == STATUS_SUCCESS);
    CHECK(g_self_suspend_previous == 0);   // NT returns the count from before the suspension
    LARGE_INTEGER five_seconds = relative_ms(5000);
    REQUIRE(NtWaitForSingleObject(thread, FALSE, g(&five_seconds)) == STATUS_WAIT_0);
    // Now that the thread has ended, resuming it reports 0 and succeeds.
    CHECK(NtResumeThread(thread, g(&previous)) == STATUS_SUCCESS);
    CHECK(previous == 0);
    NtClose(thread);
}

TEST_CASE("a self-suspended thread is resumed once per suspension, and a spurious resume does not release it early") {
    KernelFixture f;
    g_self_suspend_phase = 0;
    HANDLE thread = 0;
    REQUIRE(PsCreateSystemThreadEx(g(&thread), 0, 0, 0, nullptr, test_support::routine<&suspend_self_once>(), 0, FALSE, FALSE, 0) ==
            STATUS_SUCCESS);
    ThreadReleaser releaser(thread, 0);
    wait_for_phase(1);
    xplat_sleep_ns(50'000'000);
    // A resume that does nothing but signal the thread's condition (an unrelated wake-up) must not end the suspension.
    detail::state().dispatcher.lock();
    detail::state().dispatcher.wake_waiters();
    detail::state().dispatcher.unlock();
    xplat_sleep_ns(50'000'000);
    CHECK(g_self_suspend_phase == 1);
    ULONG previous = 99;
    CHECK(NtResumeThread(thread, g(&previous)) == STATUS_SUCCESS);
    CHECK(previous == 1);
    wait_for_phase(2);
    LARGE_INTEGER five_seconds = relative_ms(5000);
    REQUIRE(NtWaitForSingleObject(thread, FALSE, g(&five_seconds)) == STATUS_WAIT_0);
    NtClose(thread);
}

TEST_CASE("a priority set on a suspended thread is applied when it starts") {
    KernelFixture f;
    g_started = false;
    g_pending_seen = true;
    g_priority_seen = -1;
    REQUIRE(NtCreateEvent(g(&g_release_event), nullptr, NotificationEvent, FALSE) == STATUS_SUCCESS);
    HANDLE thread = 0;
    REQUIRE(PsCreateSystemThreadEx(g(&thread), 0, 0, 0, nullptr, test_support::routine<&report_start_then_wait>(), 0, TRUE, FALSE,
                                   0) == STATUS_SUCCESS);
    ThreadReleaser releaser(thread);   // the thread is suspended: a failed REQUIRE must still resume it
    PVOID body = thread_body(thread, f);
    CHECK(KeSetBasePriorityThread(body, 2) == 0);
    {
        detail::KernelState& k = detail::state();
        k.dispatcher.lock();
        const detail::ThreadContext* t = k.threads.find(xmem::host<const void>(body));
        CHECK(t != 0);
        if (t != 0) {
            CHECK(t->priority_pending);   // remembered for the start gate: only the thread itself can change its priority
        }
        k.dispatcher.unlock();
    }
    ULONG previous = 99;
    CHECK(NtResumeThread(thread, g(&previous)) == STATUS_SUCCESS);
    CHECK(previous == 1);
    wait_until(g_started);
    CHECK_FALSE(g_pending_seen);       // the thread applied it at its start gate
    CHECK(g_priority_seen == 2);
    releaser.release();
    ObfDereferenceObject(body);
    LARGE_INTEGER five_seconds = relative_ms(5000);
    REQUIRE(NtWaitForSingleObject(thread, FALSE, g(&five_seconds)) == STATUS_WAIT_0);
    NtClose(thread);
    NtClose(g_release_event);
}

TEST_CASE("destroying the kernel waits for guest threads that are still running") {
    g_slow_routine_done = false;
    {
        KernelFixture f;
        HANDLE thread = 0;
        REQUIRE(PsCreateSystemThreadEx(g(&thread), 0, 0, 0, nullptr, test_support::routine<&slow_sleeping_routine>(), 0, FALSE, FALSE, 0) ==
                STATUS_SUCCESS);
        NtClose(thread);
        f.kernel.reset();   // the thread is still sleeping in its routine, then goes through finish_guest_thread
        CHECK(g_slow_routine_done);
    }
}

// Spec M18-D1, D5: CRI's ADX server's wake-to-run latency. The resume that ends a started thread's own suspension is
// stamped, and the thread's return from its NtSuspendThread records the time since; a thread resumed at its start gate
// records nothing.
TEST_CASE("M18-D5: a self-suspended thread's wake records one wake-to-run sample; a start-gate resume none") {
    KernelFixture f;
    self_resume_latency().reset();
    g_self_suspend_phase = 0;
    HANDLE thread = 0;
    REQUIRE(PsCreateSystemThreadEx(g(&thread), 0, 0, 0, nullptr, test_support::routine<&suspend_self_once>(), 0, TRUE,
                                   FALSE, 0) == STATUS_SUCCESS);   // created suspended
    ThreadReleaser releaser(thread, 0);
    ULONG previous = 99;
    CHECK(NtResumeThread(thread, g(&previous)) == STATUS_SUCCESS);   // opens the start gate: not a wake from a suspend
    wait_for_phase(1);
    xplat_sleep_ns(50'000'000);
    CHECK(self_resume_latency().summary().count == 0);
    CHECK(NtResumeThread(thread, g(&previous)) == STATUS_SUCCESS);   // ends the self-suspension
    wait_for_phase(2);
    const LatencySummary s = self_resume_latency().summary();
    CHECK(s.count == 1);
    CHECK(s.max_ns < 1'000'000'000);   // the wake-up of a thread that was waiting, not the 50 ms it slept before
    LARGE_INTEGER five_seconds = relative_ms(5000);
    REQUIRE(NtWaitForSingleObject(thread, FALSE, g(&five_seconds)) == STATUS_WAIT_0);
    NtClose(thread);
    self_resume_latency().reset();
}

// Spec M18-D1: the thread census names each guest thread by its start routine (the game thread is 0x00147FB4).
TEST_CASE("M18-D1: a guest thread's host thread is registered as xbox thread <start routine>") {
    KernelFixture f;
    g_self_suspend_phase = 0;
    HANDLE thread = 0;
    const PKSTART_ROUTINE start = test_support::routine<&suspend_self_once>();
    REQUIRE(PsCreateSystemThreadEx(g(&thread), 0, 0, 0, nullptr, start, 0, FALSE, FALSE, 0) == STATUS_SUCCESS);
    ThreadReleaser releaser(thread, 0);
    wait_for_phase(1);
    char expected[32];
    std::snprintf(expected, sizeof expected, "xbox thread 0x%08X", unsigned(start));
    std::vector<xplat_thread_record> records(64);
    records.resize(std::min<size_t>(xplat_thread_registry(records.data(), records.size()), records.size()));
    bool found = false;
    for (const xplat_thread_record& r : records) found = found || std::string(r.name) == expected;
    CHECK_MESSAGE(found, "no registered thread named ", expected);
    releaser.release();
    wait_for_phase(2);
    LARGE_INTEGER five_seconds = relative_ms(5000);
    REQUIRE(NtWaitForSingleObject(thread, FALSE, g(&five_seconds)) == STATUS_WAIT_0);
    NtClose(thread);
}
