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
    DeleteCriticalSection(&section);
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
    CHECK(TryAcquireSRWLockExclusive(&lock) == FALSE);
    ReleaseSRWLockShared(&lock);
    writer.join();
    CHECK(writer_in);
    CHECK(TryAcquireSRWLockExclusive(&lock) == TRUE);
    ReleaseSRWLockExclusive(&lock);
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
    WakeAllConditionVariable(&ready);
    for (std::thread& consumer : consumers) consumer.join();
    CHECK(total == 5050);
}

TEST_CASE("a condition variable wait times out with ERROR_TIMEOUT") {
    CRITICAL_SECTION section;
    InitializeCriticalSection(&section);
    CONDITION_VARIABLE condition = CONDITION_VARIABLE_INIT;
    EnterCriticalSection(&section);
    CHECK(SleepConditionVariableCS(&condition, &section, 20) == FALSE);
    CHECK(GetLastError() == ERROR_TIMEOUT);
    LeaveCriticalSection(&section);
    DeleteCriticalSection(&section);
}

TEST_CASE("thread-local storage slots are per thread") {
    const DWORD slot = TlsAlloc();
    REQUIRE(slot != TLS_OUT_OF_INDEXES);
    CHECK(TlsSetValue(slot, (void*)5) == TRUE);
    std::thread other([slot] {
        CHECK(TlsGetValue(slot) == nullptr);
        TlsSetValue(slot, (void*)9);
        CHECK(TlsGetValue(slot) == (void*)9);
    });
    other.join();
    CHECK(TlsGetValue(slot) == (void*)5);
    CHECK(TlsFree(slot) == TRUE);
    const DWORD again = TlsAlloc();
    CHECK(TlsGetValue(again) == nullptr);  // a reused slot starts empty
    TlsFree(again);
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

TEST_CASE("file times convert to calendar dates") {
    FILETIME file;
    const ULONGLONG new_year_2020 = 132223104000000000ull;  // 2020-01-01 00:00:00 UTC, a Wednesday
    file.dwLowDateTime = (DWORD)new_year_2020;
    file.dwHighDateTime = (DWORD)(new_year_2020 >> 32);
    SYSTEMTIME date;
    REQUIRE(FileTimeToSystemTime(&file, &date) == TRUE);
    CHECK(date.wYear == 2020);
    CHECK(date.wMonth == 1);
    CHECK(date.wDay == 1);
    CHECK(date.wDayOfWeek == 3);
    CHECK(date.wHour == 0);
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    SYSTEMTIME utc;
    GetSystemTime(&utc);
    SYSTEMTIME from_file;
    FileTimeToSystemTime(&now, &from_file);
    CHECK(from_file.wYear == utc.wYear);
    CHECK(utc.wYear >= 2024);
    SYSTEMTIME local;
    GetLocalTime(&local);
    CHECK(local.wMonth >= 1);
    CHECK(local.wMonth <= 12);
}
