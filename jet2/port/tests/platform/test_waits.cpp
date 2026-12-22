// Events, semaphores, mutexes, timers and the wait functions, with every combination the game and the host use.
#include <windows.h>

#include <atomic>
#include <chrono>
#include <thread>
#include <vector>

#include "doctest.h"

namespace {

using Clock = std::chrono::steady_clock;

long long elapsed_ms(Clock::time_point start) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count();
}

// Runs n waiters on one handle and counts how many are released.
struct Waiters {
    Waiters(int n, HANDLE handle) {
        for (int i = 0; i < n; ++i) {
            threads.emplace_back([this, handle] {
                ++started;
                if (WaitForSingleObject(handle, 5000) == WAIT_OBJECT_0) ++released;
            });
        }
        while (started != n) Sleep(1);
        Sleep(20);  // let them block
    }
    ~Waiters() {
        for (std::thread& thread : threads) thread.join();
    }
    std::atomic<int> started{0};
    std::atomic<int> released{0};
    std::vector<std::thread> threads;
};

}  // namespace

TEST_CASE("an auto-reset event is consumed by one successful wait") {
    HANDLE event = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    REQUIRE(event != nullptr);
    CHECK(WaitForSingleObject(event, 0) == WAIT_TIMEOUT);
    CHECK(SetEvent(event) == TRUE);
    CHECK(WaitForSingleObject(event, 0) == WAIT_OBJECT_0);
    CHECK(WaitForSingleObject(event, 0) == WAIT_TIMEOUT);
    CHECK(CloseHandle(event) == TRUE);
}

TEST_CASE("a manual-reset event stays signalled until it is reset") {
    HANDLE event = CreateEventW(nullptr, TRUE, TRUE, nullptr);
    CHECK(WaitForSingleObject(event, 0) == WAIT_OBJECT_0);
    CHECK(WaitForSingleObject(event, 0) == WAIT_OBJECT_0);
    ResetEvent(event);
    CHECK(WaitForSingleObject(event, 0) == WAIT_TIMEOUT);
    CloseHandle(event);
}

TEST_CASE("each SetEvent of an auto-reset event releases exactly one of several waiters") {
    HANDLE event = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    Waiters waiters(4, event);
    for (int expected = 1; expected <= 4; ++expected) {
        SetEvent(event);
        for (int i = 0; i < 200 && waiters.released < expected; ++i) Sleep(1);
        Sleep(10);
        CHECK(waiters.released == expected);
    }
}

TEST_CASE("a manual-reset event releases every waiter") {
    HANDLE event = CreateEventA(nullptr, TRUE, FALSE, nullptr);
    {
        Waiters waiters(4, event);
        SetEvent(event);
    }
    CloseHandle(event);
}

TEST_CASE("a timeout takes at least as long as asked") {
    HANDLE event = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    const Clock::time_point start = Clock::now();
    CHECK(WaitForSingleObject(event, 40) == WAIT_TIMEOUT);
    CHECK(elapsed_ms(start) >= 40);
    CloseHandle(event);
}

TEST_CASE("a signal from another thread wakes an infinite wait") {
    HANDLE event = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    std::thread signaller([event] {
        Sleep(20);
        SetEvent(event);
    });
    CHECK(WaitForSingleObject(event, INFINITE) == WAIT_OBJECT_0);
    signaller.join();
    CloseHandle(event);
}

TEST_CASE("wait-any answers with the lowest signalled index and consumes only it") {
    HANDLE events[3];
    for (HANDLE& event : events) event = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    SetEvent(events[1]);
    SetEvent(events[2]);
    CHECK(WaitForMultipleObjects(3, events, FALSE, 0) == WAIT_OBJECT_0 + 1);
    CHECK(WaitForMultipleObjects(3, events, FALSE, 0) == WAIT_OBJECT_0 + 2);
    CHECK(WaitForMultipleObjects(3, events, FALSE, 0) == WAIT_TIMEOUT);
    std::thread signaller([&events] {
        Sleep(10);
        SetEvent(events[0]);
    });
    CHECK(WaitForMultipleObjects(3, events, FALSE, INFINITE) == WAIT_OBJECT_0);
    signaller.join();
    for (HANDLE event : events) CloseHandle(event);
}

TEST_CASE("wait-all takes nothing until everything is signalled, then takes all at once") {
    HANDLE events[2] = {CreateEventA(nullptr, FALSE, FALSE, nullptr), CreateEventA(nullptr, FALSE, FALSE, nullptr)};
    SetEvent(events[0]);
    CHECK(WaitForMultipleObjects(2, events, TRUE, 10) == WAIT_TIMEOUT);
    // The first event was not consumed by the failed wait-all.
    CHECK(WaitForSingleObject(events[0], 0) == WAIT_OBJECT_0);
    SetEvent(events[0]);
    SetEvent(events[1]);
    CHECK(WaitForMultipleObjects(2, events, TRUE, 0) == WAIT_OBJECT_0);
    CHECK(WaitForSingleObject(events[0], 0) == WAIT_TIMEOUT);
    CHECK(WaitForSingleObject(events[1], 0) == WAIT_TIMEOUT);
    for (HANDLE event : events) CloseHandle(event);
}

TEST_CASE("a blocked wait-all wakes when the last object is signalled") {
    HANDLE events[3];
    for (HANDLE& event : events) event = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    std::atomic<bool> done{false};
    std::thread waiter([&] {
        CHECK(WaitForMultipleObjects(3, events, TRUE, INFINITE) == WAIT_OBJECT_0);
        done = true;
    });
    Sleep(10);
    SetEvent(events[2]);
    SetEvent(events[0]);
    Sleep(20);
    CHECK_FALSE(done);
    SetEvent(events[1]);
    waiter.join();
    CHECK(done);
    for (HANDLE event : events) CloseHandle(event);
}

TEST_CASE("a semaphore counts and refuses to pass its maximum") {
    HANDLE semaphore = CreateSemaphoreA(nullptr, 1, 3, nullptr);
    CHECK(WaitForSingleObject(semaphore, 0) == WAIT_OBJECT_0);
    CHECK(WaitForSingleObject(semaphore, 0) == WAIT_TIMEOUT);
    LONG previous = -1;
    CHECK(ReleaseSemaphore(semaphore, 2, &previous) == TRUE);
    CHECK(previous == 0);
    CHECK(ReleaseSemaphore(semaphore, 2, nullptr) == FALSE);
    CHECK(GetLastError() == ERROR_TOO_MANY_POSTS);
    CHECK(WaitForSingleObject(semaphore, 0) == WAIT_OBJECT_0);
    CHECK(WaitForSingleObject(semaphore, 0) == WAIT_OBJECT_0);
    CHECK(WaitForSingleObject(semaphore, 0) == WAIT_TIMEOUT);
    CloseHandle(semaphore);
}

TEST_CASE("a released semaphore wakes as many waiters as counts") {
    HANDLE semaphore = CreateSemaphoreA(nullptr, 0, 10, nullptr);
    Waiters waiters(3, semaphore);
    ReleaseSemaphore(semaphore, 2, nullptr);
    Sleep(30);
    CHECK(waiters.released == 2);
    ReleaseSemaphore(semaphore, 1, nullptr);
}

TEST_CASE("a mutex is recursive and owned") {
    HANDLE mutex = CreateMutexA(nullptr, TRUE, nullptr);
    CHECK(WaitForSingleObject(mutex, 0) == WAIT_OBJECT_0);
    std::thread other([mutex] {
        CHECK(WaitForSingleObject(mutex, 0) == WAIT_TIMEOUT);
        CHECK(ReleaseMutex(mutex) == FALSE);
        CHECK(GetLastError() == ERROR_NOT_OWNER);
    });
    other.join();
    CHECK(ReleaseMutex(mutex) == TRUE);
    CHECK(ReleaseMutex(mutex) == TRUE);
    CHECK(ReleaseMutex(mutex) == FALSE);
    std::thread taker([mutex] {
        CHECK(WaitForSingleObject(mutex, 1000) == WAIT_OBJECT_0);
        CHECK(ReleaseMutex(mutex) == TRUE);
    });
    taker.join();
    CloseHandle(mutex);
}

TEST_CASE("a synchronisation timer fires once after its relative due time") {
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    REQUIRE(timer != nullptr);
    CHECK(WaitForSingleObject(timer, 0) == WAIT_TIMEOUT);
    LARGE_INTEGER due;
    due.QuadPart = -30 * 10000;  // 30 ms, in 100 ns units, relative
    const Clock::time_point start = Clock::now();
    CHECK(SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE) == TRUE);
    CHECK(WaitForSingleObject(timer, INFINITE) == WAIT_OBJECT_0);
    CHECK(elapsed_ms(start) >= 30);
    CHECK(WaitForSingleObject(timer, 10) == WAIT_TIMEOUT);
    CloseHandle(timer);
}

TEST_CASE("a manual-reset timer stays signalled") {
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_MANUAL_RESET, TIMER_ALL_ACCESS);
    LARGE_INTEGER due;
    due.QuadPart = -1 * 10000;
    SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE);
    CHECK(WaitForSingleObject(timer, 100) == WAIT_OBJECT_0);
    CHECK(WaitForSingleObject(timer, 0) == WAIT_OBJECT_0);
    CloseHandle(timer);
}

TEST_CASE("bad handles fail with ERROR_INVALID_HANDLE") {
    CHECK(WaitForSingleObject((HANDLE)(intptr_t)0x1234, 0) == WAIT_FAILED);
    CHECK(GetLastError() == ERROR_INVALID_HANDLE);
    CHECK(SetEvent(nullptr) == FALSE);
    HANDLE event = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    CHECK(CloseHandle(event) == TRUE);
    CHECK(CloseHandle(event) == FALSE);
    CHECK(SetEvent(event) == FALSE);
}

TEST_CASE("a duplicated handle names the same object") {
    HANDLE event = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    HANDLE copy = nullptr;
    CHECK(DuplicateHandle(GetCurrentProcess(), event, GetCurrentProcess(), &copy, 0, FALSE, DUPLICATE_SAME_ACCESS) ==
          TRUE);
    CHECK(copy != event);
    SetEvent(copy);
    CloseHandle(copy);
    CHECK(WaitForSingleObject(event, 0) == WAIT_OBJECT_0);
    CloseHandle(event);
}

TEST_CASE("up to MAXIMUM_WAIT_OBJECTS handles, no more") {
    std::vector<HANDLE> events;
    for (int i = 0; i < MAXIMUM_WAIT_OBJECTS + 1; ++i) events.push_back(CreateEventA(nullptr, TRUE, FALSE, nullptr));
    CHECK(WaitForMultipleObjects(MAXIMUM_WAIT_OBJECTS + 1, events.data(), FALSE, 0) == WAIT_FAILED);
    CHECK(GetLastError() == ERROR_INVALID_PARAMETER);
    SetEvent(events[63]);
    CHECK(WaitForMultipleObjects(64, events.data(), FALSE, 0) == WAIT_OBJECT_0 + 63);
    for (HANDLE event : events) CloseHandle(event);
}

namespace {
std::vector<int> g_apc_order;
void record_apc(ULONG_PTR value) { g_apc_order.push_back((int)value); }
}  // namespace

TEST_CASE("an alertable sleep runs queued APCs in order") {
    g_apc_order.clear();
    CHECK(QueueUserAPC(record_apc, GetCurrentThread(), 1) != 0);
    CHECK(QueueUserAPC(record_apc, GetCurrentThread(), 2) != 0);
    CHECK(SleepEx(0, FALSE) == 0);
    CHECK(g_apc_order.empty());
    CHECK(SleepEx(0, TRUE) == WAIT_IO_COMPLETION);
    CHECK(g_apc_order == std::vector<int>{1, 2});
    CHECK(SleepEx(0, TRUE) == 0);
}

TEST_CASE("a signalled object is taken before a pending APC") {
    g_apc_order.clear();
    HANDLE event = CreateEventA(nullptr, FALSE, TRUE, nullptr);
    QueueUserAPC(record_apc, GetCurrentThread(), 7);
    CHECK(WaitForSingleObjectEx(event, 0, TRUE) == WAIT_OBJECT_0);
    CHECK(g_apc_order.empty());
    CHECK(WaitForSingleObjectEx(event, 0, TRUE) == WAIT_IO_COMPLETION);
    CHECK(g_apc_order.size() == 1);
    CloseHandle(event);
}

TEST_CASE("an APC queued from another thread wakes an alertable wait") {
    g_apc_order.clear();
    HANDLE self = nullptr;
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &self, 0, FALSE,
                    DUPLICATE_SAME_ACCESS);
    HANDLE never = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    std::thread sender([self] {
        Sleep(20);
        QueueUserAPC(record_apc, self, 3);
    });
    CHECK(WaitForSingleObjectEx(never, INFINITE, TRUE) == WAIT_IO_COMPLETION);
    sender.join();
    CHECK(g_apc_order == std::vector<int>{3});
    CHECK(WaitForMultipleObjectsEx(1, &never, FALSE, 0, TRUE) == WAIT_TIMEOUT);
    CloseHandle(never);
    CloseHandle(self);
}

TEST_CASE("the last error is per thread") {
    SetLastError(42);
    std::thread other([] {
        SetLastError(7);
        CHECK(GetLastError() == 7);
    });
    other.join();
    CHECK(GetLastError() == 42);
}
