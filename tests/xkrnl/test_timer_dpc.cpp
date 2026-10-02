#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/kpcr.h>
#include <xkrnl/status.h>
#include <xplat/xplat.h>

#include <atomic>
#include <cstdint>

#include "kernel_fixture.h"
#include "kernel_state.h"
#include "time_util.h"

using namespace xkrnl;

namespace {

std::atomic<int> g_dpc_runs{0};
std::atomic<KDPC*> g_dpc_seen{nullptr};
std::atomic<PVOID> g_context_seen{nullptr};
std::atomic<int> g_irql_seen{-1};

void XBOXAPI record_dpc(KDPC* dpc, PVOID context, PVOID, PVOID) {
    g_dpc_seen = dpc;
    g_context_seen = context;
    g_irql_seen = detail::current_thread().kpcr[kpcr_off::Irql];
    ++g_dpc_runs;
}

bool wait_for_runs(int n) {
    for (int i = 0; i < 2000 && g_dpc_runs < n; ++i) xplat_sleep_ns(1'000'000);
    return g_dpc_runs >= n;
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
    // INT64_MIN is what XAPI builds for an infinite sleep (0x00145C43); negating it as a signed value overflows.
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

TEST_CASE("the kernel shuts down with a timer armed and a DPC pending") {
    // Declared before the fixture, so they outlive the service threads that the fixture's destructor stops.
    KDPC dpc{};
    KTIMER timer{};
    KernelFixture f;
    f.kernel->start_services();
    KeInitializeDpc(&dpc, &record_dpc, nullptr);
    KeInitializeTimerEx(&timer, NotificationTimer);
    KeSetTimer(&timer, relative_ms(60'000), &dpc);
    KfRaiseIrql(DISPATCH_LEVEL);   // the DPC stays queued
    KeInsertQueueDpc(&dpc, nullptr, nullptr);
    KfLowerIrql(PASSIVE_LEVEL);
    // The fixture's destructor stops the service threads; the test passes if that returns.
}
