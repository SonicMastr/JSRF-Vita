#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/kpcr.h>
#include <xkrnl/status.h>
#include <xplat/xplat.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <thread>

#include "kernel_fixture.h"
#include "kernel_state.h"
#include "time_util.h"

using namespace xkrnl;

namespace {

std::atomic<int> g_dpc_runs{0};
std::atomic<KDPC*> g_dpc_seen{nullptr};
std::atomic<PVOID> g_context_seen{nullptr};
std::atomic<int> g_irql_seen{-1};
std::atomic<uintptr_t> g_argument1_seen{0};
std::atomic<uintptr_t> g_argument2_seen{0};

void XBOXAPI record_dpc(KDPC* dpc, PVOID context, PVOID argument1, PVOID argument2) {
    g_dpc_seen = dpc;
    g_context_seen = context;
    g_argument1_seen = reinterpret_cast<uintptr_t>(argument1);
    g_argument2_seen = reinterpret_cast<uintptr_t>(argument2);
    g_irql_seen = detail::current_thread().kpcr[kpcr_off::Irql];
    ++g_dpc_runs;
}

bool wait_for(const std::atomic<int>& counter, int n) {
    for (int i = 0; i < 2000 && counter < n; ++i) xplat_sleep_ns(1'000'000);
    return counter >= n;
}

bool wait_for_runs(int n) {
    return wait_for(g_dpc_runs, n);
}

// DPC routines for the tests of the queue's own rules. A DPC routine runs on the DPC thread at DISPATCH_LEVEL.
std::atomic<int> g_other_runs{0};
KDPC* g_other_dpc = nullptr;           // the DPC the routines below act on
std::atomic<int> g_call_result{-1};    // what the routine's kernel call returned
KEVENT* g_event = nullptr;

// Removes the DPC queued behind it. The queue must report it as still queued.
void XBOXAPI remove_other_dpc(KDPC*, PVOID, PVOID, PVOID) {
    g_call_result = KeRemoveQueueDpc(g_other_dpc) ? 1 : 0;
    ++g_other_runs;
}

// Tries to queue the DPC that is already queued behind it. The queue must refuse.
void XBOXAPI insert_other_dpc(KDPC*, PVOID, PVOID, PVOID) {
    g_call_result = KeInsertQueueDpc(g_other_dpc, nullptr, nullptr) ? 1 : 0;
    ++g_other_runs;
}

// Queues itself once. It is off the queue while it runs, so that must work.
void XBOXAPI requeue_self_once(KDPC* self, PVOID, PVOID, PVOID) {
    if (++g_other_runs == 1) g_call_result = KeInsertQueueDpc(self, nullptr, nullptr) ? 1 : 0;
}

void XBOXAPI set_event_dpc(KDPC*, PVOID, PVOID, PVOID) {
    KeSetEvent(g_event, 0, FALSE);
}

}  // namespace

TEST_CASE("a notification timer signals at its due time and stays signaled") {
    KernelFixture f;
    f.kernel->start_services();
    KTIMER timer{};
    KeInitializeTimerEx(&timer, NotificationTimer);
    CHECK(timer.Header.Type == TimerNotificationObject);
    CHECK(timer.Header.SignalState == 0);
    const uint64_t before = xplat_monotonic_ns();
    CHECK(KeSetTimer(&timer, relative_ms(30), nullptr) == FALSE);   // was not set before
    LARGE_INTEGER two_seconds = relative_ms(2000);
    REQUIRE(KeWaitForSingleObject(&timer, 0, 0, FALSE, &two_seconds) == STATUS_WAIT_0);
    CHECK(xplat_monotonic_ns() - before >= 25'000'000);
    CHECK(timer.Header.SignalState == 1);   // notification timers are not consumed by waits
}

TEST_CASE("a synchronization timer is consumed by the wait it satisfies") {
    KernelFixture f;
    f.kernel->start_services();
    KTIMER timer{};
    KeInitializeTimerEx(&timer, SynchronizationTimer);
    CHECK(timer.Header.Type == TimerSynchronizationObject);
    KeSetTimer(&timer, relative_ms(10), nullptr);
    LARGE_INTEGER two_seconds = relative_ms(2000);
    REQUIRE(KeWaitForSingleObject(&timer, 0, 0, FALSE, &two_seconds) == STATUS_WAIT_0);
    CHECK(timer.Header.SignalState == 0);
}

TEST_CASE("a timer with a DPC queues it on expiry; the DPC runs at DISPATCH_LEVEL with its context") {
    KernelFixture f;
    f.kernel->start_services();
    g_dpc_runs = 0;
    KDPC dpc{};
    int context = 0;
    KeInitializeDpc(&dpc, &record_dpc, &context);
    CHECK(dpc.Type == DpcObject);
    KTIMER timer{};
    KeInitializeTimerEx(&timer, SynchronizationTimer);
    KeSetTimer(&timer, relative_ms(10), &dpc);
    REQUIRE(wait_for_runs(1));
    CHECK(g_dpc_seen == &dpc);
    CHECK(g_context_seen == &context);
    CHECK(g_irql_seen == DISPATCH_LEVEL);
}

TEST_CASE("an absolute due time in the past expires at once") {
    KernelFixture f;
    f.kernel->start_services();
    KTIMER timer{};
    KeInitializeTimerEx(&timer, NotificationTimer);
    KeSetTimer(&timer, LARGE_INTEGER{detail::system_time_100ns() - 10'000'000}, nullptr);
    LARGE_INTEGER two_seconds = relative_ms(2000);
    CHECK(KeWaitForSingleObject(&timer, 0, 0, FALSE, &two_seconds) == STATUS_WAIT_0);
}

TEST_CASE("KeCancelTimer removes a pending timer") {
    KernelFixture f;
    f.kernel->start_services();
    KTIMER timer{};
    KeInitializeTimerEx(&timer, NotificationTimer);
    KeSetTimer(&timer, relative_ms(10'000), nullptr);
    CHECK(KeCancelTimer(&timer) == TRUE);
    CHECK(KeCancelTimer(&timer) == FALSE);
    CHECK(KeSetTimer(&timer, relative_ms(10'000), nullptr) == FALSE);
    CHECK(KeSetTimer(&timer, relative_ms(10'000), nullptr) == TRUE);   // re-setting a pending timer
    KeCancelTimer(&timer);
    CHECK(timer.Header.SignalState == 0);
}

TEST_CASE("an enormous due time never expires, and does not overflow") {
    KernelFixture f;
    f.kernel->start_services();
    KTIMER timer{};
    KeInitializeTimerEx(&timer, NotificationTimer);
    // Extreme due times must not wrap around to "already due". INT64_MIN is the worst case: negating it as a signed
    // value overflows, and as an unsigned magnitude it is 2^63 * 100 ns, about 29000 years. (XAPI's own INT64_MIN,
    // 0x00145C43, goes to KeDelayExecutionThread, not here.)
    CHECK(KeSetTimer(&timer, LARGE_INTEGER{INT64_MIN}, nullptr) == FALSE);
    CHECK(KeSetTimer(&timer, LARGE_INTEGER{INT64_MIN + 1}, nullptr) == TRUE);
    CHECK(KeSetTimer(&timer, LARGE_INTEGER{INT64_MAX}, nullptr) == TRUE);   // an absolute time 29000 years away
    xplat_sleep_ns(30'000'000);
    CHECK(timer.Header.SignalState == 0);
    CHECK(KeCancelTimer(&timer) == TRUE);   // it was armed all along
}

TEST_CASE("queued DPCs wait while a thread is at DISPATCH_LEVEL, and can be removed (spec M2 4.2)") {
    KernelFixture f;
    f.kernel->start_services();
    g_dpc_runs = 0;
    KDPC dpc{};
    KeInitializeDpc(&dpc, &record_dpc, nullptr);
    REQUIRE(KfRaiseIrql(DISPATCH_LEVEL) == PASSIVE_LEVEL);   // the DPC thread now cannot run DPCs
    CHECK(KeInsertQueueDpc(&dpc, nullptr, nullptr) == TRUE);
    CHECK(KeInsertQueueDpc(&dpc, nullptr, nullptr) == FALSE);   // already queued
    CHECK(KeRemoveQueueDpc(&dpc) == TRUE);
    CHECK(KeRemoveQueueDpc(&dpc) == FALSE);
    CHECK(KeInsertQueueDpc(&dpc, nullptr, nullptr) == TRUE);
    xplat_sleep_ns(30'000'000);
    CHECK(g_dpc_runs == 0);
    KfLowerIrql(PASSIVE_LEVEL);
    REQUIRE(wait_for_runs(1));
    CHECK(dpc.Inserted == FALSE);   // taken off the queue before it ran
}


TEST_CASE("the kernel shuts down while a timer is armed and a DPC is being run") {
    // Declared before the fixture, so they outlive the service threads that the fixture's destructor stops.
    KDPC dpc{};
    KTIMER timer{};
    KernelFixture f;
    f.kernel->start_services();
    KeInitializeDpc(&dpc, &record_dpc, nullptr);
    KeInitializeTimerEx(&timer, NotificationTimer);
    KeSetTimer(&timer, relative_ms(60'000), &dpc);   // stays armed through the shutdown
    KfRaiseIrql(DISPATCH_LEVEL);                     // the DPC thread cannot start the DPC yet
    KeInsertQueueDpc(&dpc, nullptr, nullptr);
    KfLowerIrql(PASSIVE_LEVEL);
    // The DPC thread now races with the fixture's destructor: it either runs the DPC first or is stopped before it
    // does. Either is fine. The test passes if the destructor returns, which needs the thread to stop with a timer
    // armed and without deadlocking on the dispatch lock.
}

TEST_CASE("KeSetTimer clears the signal of a timer that has already expired") {
    KernelFixture f;
    f.kernel->start_services();
    KTIMER timer{};
    KeInitializeTimerEx(&timer, NotificationTimer);
    KeSetTimer(&timer, relative_ms(10), nullptr);
    LARGE_INTEGER two_seconds = relative_ms(2000);
    REQUIRE(KeWaitForSingleObject(&timer, 0, 0, FALSE, &two_seconds) == STATUS_WAIT_0);
    REQUIRE(timer.Header.SignalState == 1);
    CHECK(KeSetTimer(&timer, relative_ms(10'000), nullptr) == FALSE);   // it had expired, so it was not armed
    CHECK(timer.Header.SignalState == 0);
    LARGE_INTEGER poll{};
    CHECK(KeWaitForSingleObject(&timer, 0, 0, FALSE, &poll) == STATUS_TIMEOUT);
    KeCancelTimer(&timer);
}

TEST_CASE("re-arming a pending timer to an earlier time makes it fire at the earlier time") {
    KernelFixture f;
    f.kernel->start_services();
    KTIMER timer{};
    KeInitializeTimerEx(&timer, NotificationTimer);
    KeSetTimer(&timer, relative_ms(60'000), nullptr);
    const uint64_t before = xplat_monotonic_ns();
    CHECK(KeSetTimer(&timer, relative_ms(30), nullptr) == TRUE);
    LARGE_INTEGER ten_seconds = relative_ms(10'000);
    REQUIRE(KeWaitForSingleObject(&timer, 0, 0, FALSE, &ten_seconds) == STATUS_WAIT_0);
    CHECK(xplat_monotonic_ns() - before < 5'000'000'000);
}

TEST_CASE("a timer's DPC gets the system time at expiry as its two system arguments") {
    // NT's KiTimerListExpire passes KeQuerySystemTime's low and high dwords as SystemArgument1 and SystemArgument2.
    KernelFixture f;
    f.kernel->start_services();
    g_dpc_runs = 0;
    KDPC dpc{};
    KeInitializeDpc(&dpc, &record_dpc, nullptr);
    KTIMER timer{};
    KeInitializeTimerEx(&timer, NotificationTimer);
    const int64_t before = detail::system_time_100ns();
    KeSetTimer(&timer, relative_ms(20), &dpc);
    REQUIRE(wait_for_runs(1));
    const int64_t after = detail::system_time_100ns();
    const int64_t seen = int64_t((uint64_t(uint32_t(g_argument2_seen)) << 32) | uint32_t(g_argument1_seen));
    CHECK(seen >= before + 20 * 10'000 - 10'000);   // not before the due time (1 ms of clock slack)
    CHECK(seen <= after);
}

TEST_CASE("KeInsertQueueDpc keeps the arguments it was given") {
    KernelFixture f;
    f.kernel->start_services();
    g_dpc_runs = 0;
    KDPC dpc{};
    KeInitializeDpc(&dpc, &record_dpc, nullptr);
    CHECK(KeInsertQueueDpc(&dpc, reinterpret_cast<PVOID>(0x1234), reinterpret_cast<PVOID>(0x5678)) == TRUE);
    REQUIRE(wait_for_runs(1));
    CHECK(g_argument1_seen == 0x1234);
    CHECK(g_argument2_seen == 0x5678);
}

TEST_CASE("a DPC removed by an earlier DPC of the same batch never runs") {
    KernelFixture f;
    f.kernel->start_services();
    g_dpc_runs = 0;
    g_other_runs = 0;
    g_call_result = -1;
    KDPC remover{}, victim{};
    KeInitializeDpc(&remover, &remove_other_dpc, nullptr);
    KeInitializeDpc(&victim, &record_dpc, nullptr);
    g_other_dpc = &victim;
    KfRaiseIrql(DISPATCH_LEVEL);   // both are queued before the DPC thread takes any
    KeInsertQueueDpc(&remover, nullptr, nullptr);
    KeInsertQueueDpc(&victim, nullptr, nullptr);
    KfLowerIrql(PASSIVE_LEVEL);
    REQUIRE(wait_for(g_other_runs, 1));
    xplat_sleep_ns(30'000'000);
    CHECK(g_call_result == 1);   // the victim was still queued, so the removal worked
    CHECK(g_dpc_runs == 0);
    CHECK(victim.Inserted == FALSE);
}

TEST_CASE("a DPC already queued behind the running one cannot be queued again, and runs once") {
    KernelFixture f;
    f.kernel->start_services();
    g_dpc_runs = 0;
    g_other_runs = 0;
    g_call_result = -1;
    KDPC inserter{}, target{};
    KeInitializeDpc(&inserter, &insert_other_dpc, nullptr);
    KeInitializeDpc(&target, &record_dpc, nullptr);
    g_other_dpc = &target;
    KfRaiseIrql(DISPATCH_LEVEL);
    KeInsertQueueDpc(&inserter, nullptr, nullptr);
    KeInsertQueueDpc(&target, nullptr, nullptr);
    KfLowerIrql(PASSIVE_LEVEL);
    REQUIRE(wait_for_runs(1));
    xplat_sleep_ns(30'000'000);
    CHECK(g_call_result == 0);
    CHECK(g_dpc_runs == 1);
}

TEST_CASE("a DPC can queue itself again while it runs, once per insert") {
    KernelFixture f;
    f.kernel->start_services();
    g_other_runs = 0;
    g_call_result = -1;
    KDPC dpc{};
    KeInitializeDpc(&dpc, &requeue_self_once, nullptr);
    KeInsertQueueDpc(&dpc, nullptr, nullptr);
    REQUIRE(wait_for(g_other_runs, 2));
    xplat_sleep_ns(30'000'000);
    CHECK(g_call_result == 1);
    CHECK(g_other_runs == 2);
}

TEST_CASE("a DPC can signal an event a thread is waiting on") {
    KernelFixture f;
    f.kernel->start_services();
    KEVENT event{};
    detail::init_dispatcher_header(event.Header, EventNotificationObject, sizeof(KEVENT) / 4, 0);
    g_event = &event;
    KDPC dpc{};
    KeInitializeDpc(&dpc, &set_event_dpc, nullptr);
    // The DPC is queued from another thread once the wait has started.
    std::thread queuer([&dpc] {
        xplat_sleep_ns(20'000'000);
        KeInsertQueueDpc(&dpc, nullptr, nullptr);
    });
    LARGE_INTEGER two_seconds = relative_ms(2000);
    CHECK(KeWaitForSingleObject(&event, 0, 0, FALSE, &two_seconds) == STATUS_WAIT_0);
    queuer.join();
}

// A DPC routine is guest code on the DPC thread with that thread's fake KPCR installed, so a CRT TLS access
// ([StackBase + _tls_index*4], spec M2 §4.3) must find a real TLS area, laid out like every guest thread's.
std::atomic<uint32_t> g_dpc_tls_size{~0u};
std::atomic<bool> g_dpc_tls_laid_out{false};

void XBOXAPI inspect_dpc_thread_tls(KDPC*, PVOID, PVOID, PVOID) {
    detail::ThreadContext& self = detail::current_thread();
    uint32_t stack_base = 0;
    uint32_t first_dword = 0;
    std::memcpy(&stack_base, self.kpcr + kpcr_off::StackBase, 4);
    std::memcpy(&first_dword, self.tls_data, 4);
    g_dpc_tls_laid_out = stack_base == uint32_t(uintptr_t(self.tls_data)) + self.tls_size &&
                         first_dword == uint32_t(uintptr_t(self.tls_data)) + 4;
    g_dpc_tls_size = self.tls_size;
    ++g_dpc_runs;
}

TEST_CASE("the timer/DPC thread has a TLS area laid out like a guest thread's (spec M2 §4.3)") {
    static const uint8_t raw[4] = {0xDE, 0xAD, 0xBE, 0xEF};
    Config config;
    config.tls = TlsTemplate{raw, 0x0C};
    Kernel kernel(std::move(config), HostHooks{});
    kernel.make_current();
    kernel.start_services();
    g_dpc_runs = 0;
    KDPC dpc{};
    KeInitializeDpc(&dpc, &inspect_dpc_thread_tls, nullptr);
    KeInsertQueueDpc(&dpc, nullptr, nullptr);
    REQUIRE(wait_for_runs(1));
    CHECK(g_dpc_tls_size == 0x14);   // the same size xapi_tls_size() gives the template
    CHECK(g_dpc_tls_laid_out);
}

TEST_CASE("the timer/DPC thread runs at high host priority (spec M3a-R4)") {
    {
        std::lock_guard<std::mutex> guard(g_log_lock);
        g_log.clear();
    }
    KernelFixture f(HostHooks{nullptr, &capture_log});
    f.kernel->start_services();
    // The thread logs once it has raised itself, so the line is the proof that the host accepted the priority.
    bool seen = false;
    for (int i = 0; i < 2000 && !seen; ++i) {
        seen = count_log_lines_starting_with("timer/DPC thread: host priority HIGH") > 0;
        if (!seen) xplat_sleep_ns(1'000'000);
    }
    CHECK(seen);
    CHECK(count_log_lines_starting_with("timer/DPC thread: could not raise") == 0);
}
