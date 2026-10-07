#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/status.h>
#include <xplat/xplat.h>

#include <atomic>
#include <thread>
#include <vector>

#include "kernel_fixture.h"
#include "kernel_state.h"
#include "time_util.h"

using namespace xkrnl;

namespace {

KEVENT& make_event(EVENT_TYPE type, bool signaled) {
    KEVENT& e = test_support::GuestBlock::current()->object<KEVENT>();
    detail::init_dispatcher_header(e.Header, UCHAR(type), sizeof(KEVENT) / 4, signaled ? 1 : 0);
    return e;
}

int g_apc_calls = 0;
PVOID g_apc_context = 0;
IO_STATUS_BLOCK* g_apc_iosb = nullptr;
void XBOXAPI record_apc(PVOID context, IO_STATUS_BLOCK* iosb, ULONG) {
    ++g_apc_calls;
    g_apc_context = context;
    g_apc_iosb = iosb;
}

}  // namespace

TEST_CASE("KeWaitForSingleObject: poll, relative timeout, and a signal from another thread") {
    KernelFixture f;
    KEVENT& e = make_event(SynchronizationEvent, false);
    LARGE_INTEGER zero{0};
    CHECK(KeWaitForSingleObject(g(&e), 0, kKernelMode, FALSE, g(&zero)) == STATUS_TIMEOUT);
    LARGE_INTEGER twenty_ms = relative_ms(20);
    const uint64_t before = xplat_monotonic_ns();
    CHECK(KeWaitForSingleObject(g(&e), 0, kKernelMode, FALSE, g(&twenty_ms)) == STATUS_TIMEOUT);
    CHECK(xplat_monotonic_ns() - before >= 19'000'000);

    std::thread setter([&] {
        xplat_sleep_ns(20'000'000);
        KeSetEvent(g(&e), 0, FALSE);
    });
    CHECK(KeWaitForSingleObject(g(&e), 0, kKernelMode, FALSE, nullptr) == STATUS_WAIT_0);   // null timeout: forever
    setter.join();
    CHECK(e.Header.SignalState == 0);   // a synchronization event resets when it satisfies a wait
}

TEST_CASE("an absolute timeout in the past returns at once") {
    KernelFixture f;
    KEVENT& e = make_event(NotificationEvent, false);
    LARGE_INTEGER past{detail::system_time_100ns() - 10'000'000};   // one second ago
    CHECK(KeWaitForSingleObject(g(&e), 0, kKernelMode, FALSE, g(&past)) == STATUS_TIMEOUT);
}

TEST_CASE("a notification event releases every waiter and stays signaled until cleared") {
    KernelFixture f;
    HANDLE h = 0;
    REQUIRE(NtCreateEvent(g(&h), nullptr, NotificationEvent, FALSE) == STATUS_SUCCESS);
    std::atomic<int> woke{0};
    std::vector<std::thread> waiters;
    for (int i = 0; i < 3; ++i) {
        waiters.emplace_back([&] {
            if (NtWaitForSingleObject(h, FALSE, nullptr) == STATUS_WAIT_0) ++woke;
        });
    }
    xplat_sleep_ns(30'000'000);
    CHECK(woke == 0);
    LONG previous = -1;
    CHECK(NtSetEvent(h, g(&previous)) == STATUS_SUCCESS);
    CHECK(previous == 0);
    for (auto& w : waiters) w.join();
    CHECK(woke == 3);
    LARGE_INTEGER zero{0};
    CHECK(NtWaitForSingleObject(h, FALSE, g(&zero)) == STATUS_WAIT_0);    // still signaled
    CHECK(NtClearEvent(h) == STATUS_SUCCESS);
    CHECK(NtWaitForSingleObjectEx(h, kUserMode, FALSE, g(&zero)) == STATUS_TIMEOUT);
    CHECK(NtClose(h) == STATUS_SUCCESS);
}

TEST_CASE("a synchronization event releases exactly one waiter per signal") {
    KernelFixture f;
    HANDLE h = 0;
    REQUIRE(NtCreateEvent(g(&h), nullptr, SynchronizationEvent, FALSE) == STATUS_SUCCESS);
    std::atomic<int> woke{0};
    auto waiter = [&] {
        LARGE_INTEGER timeout = relative_ms(300);
        if (NtWaitForSingleObject(h, FALSE, g(&timeout)) == STATUS_WAIT_0) ++woke;
    };
    std::thread a(waiter), b(waiter);
    xplat_sleep_ns(30'000'000);
    CHECK(NtSetEvent(h, nullptr) == STATUS_SUCCESS);
    a.join();
    b.join();
    CHECK(woke == 1);
    NtClose(h);
}

TEST_CASE("NtWaitForMultipleObjectsEx: WaitAny returns the index, WaitAll needs every object at once") {
    KernelFixture f;
    HANDLE a = 0, b = 0;
    REQUIRE(NtCreateEvent(g(&a), nullptr, NotificationEvent, FALSE) == STATUS_SUCCESS);
    REQUIRE(NtCreateEvent(g(&b), nullptr, NotificationEvent, TRUE) == STATUS_SUCCESS);
    HANDLE both[2] = {a, b};
    LARGE_INTEGER zero{0};
    CHECK(NtWaitForMultipleObjectsEx(2, g(both, 2), WaitAny, kUserMode, FALSE, g(&zero)) == STATUS_WAIT_0 + 1);
    CHECK(NtWaitForMultipleObjectsEx(2, g(both, 2), WaitAll, kUserMode, FALSE, g(&zero)) == STATUS_TIMEOUT);
    REQUIRE(NtSetEvent(a, nullptr) == STATUS_SUCCESS);
    CHECK(NtWaitForMultipleObjectsEx(2, g(both, 2), WaitAll, kUserMode, FALSE, g(&zero)) == STATUS_WAIT_0);
    // MAXIMUM_WAIT_OBJECTS is 64; the count is checked before the array is read.
    CHECK(NtWaitForMultipleObjectsEx(65, g(both, 2), WaitAny, kUserMode, FALSE, g(&zero)) == STATUS_INVALID_PARAMETER);
    HANDLE bad[2] = {a, HANDLE(0x7FF0)};
    CHECK(NtWaitForMultipleObjectsEx(2, g(bad, 2), WaitAny, kUserMode, FALSE, g(&zero)) == STATUS_INVALID_HANDLE);
    NtClose(a);
    NtClose(b);
}

TEST_CASE("an alertable wait delivers queued user APCs and returns STATUS_USER_APC") {
    KernelFixture f;
    detail::ThreadContext& self = detail::current_thread();
    int& marker = f.block.object<int>();
    IO_STATUS_BLOCK& iosb = f.block.object<IO_STATUS_BLOCK>();
    detail::state().dispatcher.queue_user_apc(self, detail::UserApc{test_support::routine<&record_apc>(), test_support::GuestBlock::addr(&marker),
                                                                    test_support::GuestBlock::ptr(&iosb)});
    KEVENT& e = make_event(NotificationEvent, false);
    LARGE_INTEGER zero{0};
    g_apc_calls = 0;
    CHECK(KeWaitForSingleObject(g(&e), 0, kUserMode, FALSE, g(&zero)) == STATUS_TIMEOUT);   // not alertable: the APC waits
    CHECK(g_apc_calls == 0);
    LARGE_INTEGER one_second = relative_ms(1000);
    CHECK(KeWaitForSingleObject(g(&e), 0, kUserMode, TRUE, g(&one_second)) == STATUS_USER_APC);
    CHECK(g_apc_calls == 1);
    CHECK(g_apc_context == test_support::GuestBlock::addr(&marker));
    CHECK(g_apc_iosb == &iosb);
}

TEST_CASE("an INFINITE relative interval (INT64_MIN, as XAPI's SleepEx builds it) waits forever") {
    // XAPI's SleepEx (0x00145C43) builds 0x8000000000000000 for INFINITE. Negating it overflows, and the
    // 100 ns -> ns conversion wraps, so a naive deadline is "now" and the wait times out at once.
    KernelFixture f;
    KEVENT& e = make_event(NotificationEvent, false);
    LARGE_INTEGER forever{INT64_MIN};
    std::thread setter([&] {
        xplat_sleep_ns(20'000'000);
        KeSetEvent(g(&e), 0, FALSE);
    });
    CHECK(KeWaitForSingleObject(g(&e), 0, kKernelMode, FALSE, g(&forever)) == STATUS_WAIT_0);
    setter.join();
}

TEST_CASE("huge relative and absolute timeouts saturate to forever instead of wrapping") {
    KernelFixture f;
    KEVENT& e = make_event(NotificationEvent, false);
    LARGE_INTEGER huge_relative{-(INT64_MAX / 2)};   // ~1.4e18 ticks: x100 overflows 64 bits
    LARGE_INTEGER huge_absolute{INT64_MAX};          // the year 30828
    // Each wait starts on an unsignaled event and is released by another thread once it is asleep, so the
    // saturated deadline is really the one the wait used.
    for (LARGE_INTEGER* timeout : {&huge_relative, &huge_absolute}) {
        e.Header.SignalState = 0;
        std::thread setter([&] {
            xplat_sleep_ns(60'000'000);
            KeSetEvent(g(&e), 0, FALSE);
        });
        CHECK(KeWaitForSingleObject(g(&e), 0, kKernelMode, FALSE, g(timeout)) == STATUS_WAIT_0);
        setter.join();
    }
}

TEST_CASE("a future absolute timeout times out after about that long") {
    KernelFixture f;
    KEVENT& e = make_event(NotificationEvent, false);
    LARGE_INTEGER in_30_ms{detail::system_time_100ns() + 300'000};
    const uint64_t before = xplat_monotonic_ns();
    CHECK(KeWaitForSingleObject(g(&e), 0, kKernelMode, FALSE, g(&in_30_ms)) == STATUS_TIMEOUT);
    const uint64_t elapsed = xplat_monotonic_ns() - before;
    CHECK(elapsed >= 20'000'000);
    CHECK(elapsed < 2'000'000'000);
}

TEST_CASE("WaitAll consumes every synchronization event it waited for") {
    KernelFixture f;
    HANDLE a = 0, b = 0;
    REQUIRE(NtCreateEvent(g(&a), nullptr, SynchronizationEvent, TRUE) == STATUS_SUCCESS);
    REQUIRE(NtCreateEvent(g(&b), nullptr, SynchronizationEvent, TRUE) == STATUS_SUCCESS);
    HANDLE both[2] = {a, b};
    LARGE_INTEGER zero{0};
    CHECK(NtWaitForMultipleObjectsEx(2, g(both, 2), WaitAll, kUserMode, FALSE, g(&zero)) == STATUS_WAIT_0);
    CHECK(NtWaitForSingleObject(a, FALSE, g(&zero)) == STATUS_TIMEOUT);   // both were reset by the wait
    CHECK(NtWaitForSingleObject(b, FALSE, g(&zero)) == STATUS_TIMEOUT);
    NtClose(a);
    NtClose(b);
}

TEST_CASE("an APC queued from another thread wakes an infinite alertable wait") {
    KernelFixture f;
    detail::ThreadContext& self = detail::current_thread();
    KEVENT& e = make_event(NotificationEvent, false);
    int& marker = f.block.object<int>();
    IO_STATUS_BLOCK& iosb = f.block.object<IO_STATUS_BLOCK>();
    g_apc_calls = 0;
    std::thread queuer([&] {
        xplat_sleep_ns(30'000'000);
        detail::state().dispatcher.queue_user_apc(self, detail::UserApc{test_support::routine<&record_apc>(), test_support::GuestBlock::addr(&marker),
                                                                    test_support::GuestBlock::ptr(&iosb)});
    });
    // The wait has no timeout, so only queue_user_apc's wake-up can end it with STATUS_USER_APC. The watchdog just
    // signals the event after 3 s, so a missing wake-up fails the checks below instead of hanging the test run.
    std::atomic<bool> finished{false};
    std::thread watchdog([&] {
        for (int i = 0; i < 60 && !finished; ++i) xplat_sleep_ns(50'000'000);
        if (!finished) KeSetEvent(g(&e), 0, FALSE);
    });
    const uint64_t before = xplat_monotonic_ns();
    const NTSTATUS status = KeWaitForSingleObject(g(&e), 0, kUserMode, TRUE, nullptr);
    const uint64_t elapsed = xplat_monotonic_ns() - before;
    finished = true;
    queuer.join();
    watchdog.join();
    CHECK(status == STATUS_USER_APC);
    CHECK(elapsed < 1'000'000'000);   // woken by the APC at ~30 ms, not by the watchdog
    CHECK(g_apc_calls == 1);
}

TEST_CASE("user APCs are delivered only to alertable waits in user mode") {
    KernelFixture f;
    detail::ThreadContext& self = detail::current_thread();
    int& marker = f.block.object<int>();
    IO_STATUS_BLOCK& iosb = f.block.object<IO_STATUS_BLOCK>();
    detail::state().dispatcher.queue_user_apc(self, detail::UserApc{test_support::routine<&record_apc>(), test_support::GuestBlock::addr(&marker),
                                                                    test_support::GuestBlock::ptr(&iosb)});
    KEVENT& e = make_event(NotificationEvent, false);
    LARGE_INTEGER zero{0};
    g_apc_calls = 0;
    CHECK(KeWaitForSingleObject(g(&e), 0, kKernelMode, TRUE, g(&zero)) == STATUS_TIMEOUT);
    CHECK(g_apc_calls == 0);
    CHECK(KeWaitForSingleObject(g(&e), 0, kUserMode, TRUE, g(&zero)) == STATUS_USER_APC);
    CHECK(g_apc_calls == 1);
}

TEST_CASE("a wait that can block is refused at DISPATCH_LEVEL; a poll is fine") {
    // Sleeping at DISPATCH_LEVEL would keep the dispatch lock while asleep; NT forbids it. The kernel aborts on it,
    // so the rule is tested as a predicate (detail::wait_allowed_at_irql) plus the allowed poll through the real call.
    LARGE_INTEGER zero{0};
    LARGE_INTEGER one_ms = relative_ms(1);
    CHECK(detail::wait_allowed_at_irql(PASSIVE_LEVEL, nullptr));
    CHECK(detail::wait_allowed_at_irql(APC_LEVEL, &one_ms));
    CHECK_FALSE(detail::wait_allowed_at_irql(DISPATCH_LEVEL, nullptr));
    CHECK_FALSE(detail::wait_allowed_at_irql(DISPATCH_LEVEL, &one_ms));
    CHECK(detail::wait_allowed_at_irql(DISPATCH_LEVEL, &zero));

    KernelFixture f;
    KEVENT& e = make_event(NotificationEvent, false);
    REQUIRE(KfRaiseIrql(DISPATCH_LEVEL) == PASSIVE_LEVEL);
    CHECK(KeWaitForSingleObject(g(&e), 0, kKernelMode, FALSE, g(&zero)) == STATUS_TIMEOUT);
    KfLowerIrql(PASSIVE_LEVEL);
}
