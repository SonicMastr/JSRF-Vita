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

KEVENT make_event(EVENT_TYPE type, bool signaled) {
    KEVENT e{};
    detail::init_dispatcher_header(e.Header, UCHAR(type), sizeof(KEVENT) / 4, signaled ? 1 : 0);
    return e;
}

int g_apc_calls = 0;
PVOID g_apc_context = nullptr;
IO_STATUS_BLOCK* g_apc_iosb = nullptr;
void XBOXAPI record_apc(PVOID context, IO_STATUS_BLOCK* iosb, ULONG) {
    ++g_apc_calls;
    g_apc_context = context;
    g_apc_iosb = iosb;
}

}  // namespace

TEST_CASE("KeWaitForSingleObject: poll, relative timeout, and a signal from another thread") {
    KernelFixture f;
    KEVENT e = make_event(SynchronizationEvent, false);
    LARGE_INTEGER zero{0};
    CHECK(KeWaitForSingleObject(&e, 0, 0, FALSE, &zero) == STATUS_TIMEOUT);
    LARGE_INTEGER twenty_ms = relative_ms(20);
    const uint64_t before = xplat_monotonic_ns();
    CHECK(KeWaitForSingleObject(&e, 0, 0, FALSE, &twenty_ms) == STATUS_TIMEOUT);
    CHECK(xplat_monotonic_ns() - before >= 19'000'000);

    std::thread setter([&] {
        xplat_sleep_ns(20'000'000);
        KeSetEvent(&e, 0, FALSE);
    });
    CHECK(KeWaitForSingleObject(&e, 0, 0, FALSE, nullptr) == STATUS_WAIT_0);   // null timeout: forever
    setter.join();
    CHECK(e.Header.SignalState == 0);   // a synchronization event resets when it satisfies a wait
}

TEST_CASE("an absolute timeout in the past returns at once") {
    KernelFixture f;
    KEVENT e = make_event(NotificationEvent, false);
    LARGE_INTEGER past{detail::system_time_100ns() - 10'000'000};   // one second ago
    CHECK(KeWaitForSingleObject(&e, 0, 0, FALSE, &past) == STATUS_TIMEOUT);
}

TEST_CASE("a notification event releases every waiter and stays signaled until cleared") {
    KernelFixture f;
    HANDLE h = nullptr;
    REQUIRE(NtCreateEvent(&h, nullptr, NotificationEvent, FALSE) == STATUS_SUCCESS);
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
    CHECK(NtSetEvent(h, &previous) == STATUS_SUCCESS);
    CHECK(previous == 0);
    for (auto& w : waiters) w.join();
    CHECK(woke == 3);
    LARGE_INTEGER zero{0};
    CHECK(NtWaitForSingleObject(h, FALSE, &zero) == STATUS_WAIT_0);    // still signaled
    CHECK(NtClearEvent(h) == STATUS_SUCCESS);
    CHECK(NtWaitForSingleObjectEx(h, 1, FALSE, &zero) == STATUS_TIMEOUT);
    CHECK(NtClose(h) == STATUS_SUCCESS);
}

TEST_CASE("a synchronization event releases exactly one waiter per signal") {
    KernelFixture f;
    HANDLE h = nullptr;
    REQUIRE(NtCreateEvent(&h, nullptr, SynchronizationEvent, FALSE) == STATUS_SUCCESS);
    std::atomic<int> woke{0};
    auto waiter = [&] {
        LARGE_INTEGER timeout = relative_ms(300);
        if (NtWaitForSingleObject(h, FALSE, &timeout) == STATUS_WAIT_0) ++woke;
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
    HANDLE a = nullptr, b = nullptr;
    REQUIRE(NtCreateEvent(&a, nullptr, NotificationEvent, FALSE) == STATUS_SUCCESS);
    REQUIRE(NtCreateEvent(&b, nullptr, NotificationEvent, TRUE) == STATUS_SUCCESS);
    HANDLE both[2] = {a, b};
    LARGE_INTEGER zero{0};
    CHECK(NtWaitForMultipleObjectsEx(2, both, WaitAny, 1, FALSE, &zero) == STATUS_WAIT_0 + 1);
    CHECK(NtWaitForMultipleObjectsEx(2, both, WaitAll, 1, FALSE, &zero) == STATUS_TIMEOUT);
    REQUIRE(NtSetEvent(a, nullptr) == STATUS_SUCCESS);
    CHECK(NtWaitForMultipleObjectsEx(2, both, WaitAll, 1, FALSE, &zero) == STATUS_WAIT_0);
    // MAXIMUM_WAIT_OBJECTS is 64; the count is checked before the array is read.
    CHECK(NtWaitForMultipleObjectsEx(65, both, WaitAny, 1, FALSE, &zero) == STATUS_INVALID_PARAMETER);
    HANDLE bad[2] = {a, reinterpret_cast<HANDLE>(uintptr_t(0x7FF0))};
    CHECK(NtWaitForMultipleObjectsEx(2, bad, WaitAny, 1, FALSE, &zero) == STATUS_INVALID_HANDLE);
    NtClose(a);
    NtClose(b);
}

TEST_CASE("an alertable wait delivers queued user APCs and returns STATUS_USER_APC") {
    KernelFixture f;
    detail::ThreadContext& self = detail::current_thread();
    int marker = 0;
    IO_STATUS_BLOCK iosb{};
    detail::state().dispatcher.queue_user_apc(self, detail::UserApc{&record_apc, &marker, &iosb});
    KEVENT e = make_event(NotificationEvent, false);
    LARGE_INTEGER zero{0};
    g_apc_calls = 0;
    CHECK(KeWaitForSingleObject(&e, 0, 1, FALSE, &zero) == STATUS_TIMEOUT);   // not alertable: the APC waits
    CHECK(g_apc_calls == 0);
    LARGE_INTEGER one_second = relative_ms(1000);
    CHECK(KeWaitForSingleObject(&e, 0, 1, TRUE, &one_second) == STATUS_USER_APC);
    CHECK(g_apc_calls == 1);
    CHECK(g_apc_context == &marker);
    CHECK(g_apc_iosb == &iosb);
}
