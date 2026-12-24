// Critical sections, SRW locks, condition variables, thread-local storage and the clocks.
#include <windows.h>

#include <atomic>
#include <functional>
#include <thread>
#include <vector>

#include "doctest.h"

namespace {

void hammer(int threads, const std::function<void()>& body) {
    std::vector<std::thread> pool;
    for (int i = 0; i < threads; ++i) pool.emplace_back(body);
    for (std::thread& thread : pool) thread.join();
}

}  // namespace

TEST_CASE("a critical section excludes and is recursive") {
    CRITICAL_SECTION section;
    InitializeCriticalSection(&section);
    int counter = 0;
    hammer(4, [&] {
        for (int i = 0; i < 5000; ++i) {
            EnterCriticalSection(&section);
            EnterCriticalSection(&section);
            ++counter;
            LeaveCriticalSection(&section);
            LeaveCriticalSection(&section);
        }
    });
    CHECK(counter == 20000);
    EnterCriticalSection(&section);
    CHECK(TryEnterCriticalSection(&section) == TRUE);
    std::thread other([&] { CHECK(TryEnterCriticalSection(&section) == FALSE); });
    other.join();
    LeaveCriticalSection(&section);
    LeaveCriticalSection(&section);
    std::thread taker([&] {
        CHECK(TryEnterCriticalSection(&section) == TRUE);
        LeaveCriticalSection(&section);
    });
    taker.join();
}

TEST_CASE("a zero-filled critical section works without initialisation") {
    static CRITICAL_SECTION section;  // the game has sections it never initialises
    int counter = 0;
    hammer(3, [&] {
        for (int i = 0; i < 3000; ++i) {
            EnterCriticalSection(&section);
            ++counter;
            LeaveCriticalSection(&section);
        }
    });
    CHECK(counter == 9000);
}

TEST_CASE("an SRW lock lets readers share and writers exclude") {
    SRWLOCK lock = SRWLOCK_INIT;
    AcquireSRWLockShared(&lock);
    std::atomic<bool> second_reader{false};
    std::thread reader([&] {
        AcquireSRWLockShared(&lock);
        second_reader = true;
        ReleaseSRWLockShared(&lock);
    });
    reader.join();
    CHECK(second_reader);
    std::atomic<bool> writer_in{false};
    std::thread writer([&] {
        AcquireSRWLockExclusive(&lock);
        writer_in = true;
        ReleaseSRWLockExclusive(&lock);
    });
    Sleep(20);
    CHECK_FALSE(writer_in);
    ReleaseSRWLockShared(&lock);
    writer.join();
    CHECK(writer_in);
}

TEST_CASE("an SRW lock keeps a shared counter consistent") {
    SRWLOCK lock = SRWLOCK_INIT;
    long first = 0, second = 0;
    std::atomic<int> torn{0};
    hammer(2, [&] {
        for (int i = 0; i < 3000; ++i) {
            AcquireSRWLockExclusive(&lock);
            ++first;
            ++second;
            ReleaseSRWLockExclusive(&lock);
            AcquireSRWLockShared(&lock);
            if (first != second) ++torn;
            ReleaseSRWLockShared(&lock);
        }
    });
    CHECK(first == 6000);
    CHECK(torn == 0);
}

TEST_CASE("a condition variable hands items from producer to consumers") {
    SRWLOCK lock = SRWLOCK_INIT;
    CONDITION_VARIABLE ready = CONDITION_VARIABLE_INIT;
    std::vector<int> queue;
    bool finished = false;
    std::atomic<int> total{0};
    std::vector<std::thread> consumers;
    for (int c = 0; c < 3; ++c) {
        consumers.emplace_back([&] {
            AcquireSRWLockExclusive(&lock);
            for (;;) {
                while (queue.empty() && !finished) SleepConditionVariableSRW(&ready, &lock, INFINITE, 0);
                if (queue.empty()) break;
                total += queue.back();
                queue.pop_back();
            }
            ReleaseSRWLockExclusive(&lock);
        });
    }
    for (int i = 1; i <= 100; ++i) {
        AcquireSRWLockExclusive(&lock);
        queue.push_back(i);
        ReleaseSRWLockExclusive(&lock);
        WakeConditionVariable(&ready);
    }
    AcquireSRWLockExclusive(&lock);
    finished = true;
    ReleaseSRWLockExclusive(&lock);
    for (int c = 0; c < 3; ++c) WakeConditionVariable(&ready);
    for (std::thread& consumer : consumers) consumer.join();
    CHECK(total == 5050);
}

TEST_CASE("a condition variable wait times out with ERROR_TIMEOUT") {
    SRWLOCK lock = SRWLOCK_INIT;
    CONDITION_VARIABLE condition = CONDITION_VARIABLE_INIT;
    AcquireSRWLockExclusive(&lock);
    CHECK(SleepConditionVariableSRW(&condition, &lock, 20, 0) == FALSE);
    CHECK(GetLastError() == ERROR_TIMEOUT);
    ReleaseSRWLockExclusive(&lock);
}

TEST_CASE("the performance counter runs at its frequency across a sleep") {
    LARGE_INTEGER frequency, before, after;
    QueryPerformanceFrequency(&frequency);
    CHECK(frequency.QuadPart == 10000000);
    QueryPerformanceCounter(&before);
    const DWORD tick = GetTickCount();
    const ULONGLONG tick64 = GetTickCount64();
    Sleep(30);
    QueryPerformanceCounter(&after);
    CHECK(after.QuadPart - before.QuadPart >= 30 * 10000);
    CHECK(GetTickCount() - tick >= 29);
    CHECK(GetTickCount64() - tick64 >= 29);
}

TEST_CASE("the time of day, as a file time and as a local calendar date") {
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    // FILETIME counts 100 ns units from 1601: this is 2024-01-01 00:00:00 UTC.
    CHECK(((ULONGLONG)now.dwHighDateTime << 32 | now.dwLowDateTime) >= 133485408000000000ull);
    SYSTEMTIME local;
    GetLocalTime(&local);
    CHECK(local.wYear >= 2024);
    CHECK(local.wMonth >= 1);
    CHECK(local.wMonth <= 12);
}
