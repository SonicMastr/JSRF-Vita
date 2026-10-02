#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/status.h>

#include <atomic>
#include <chrono>
#include <thread>

#include "kernel_fixture.h"
#include "time_util.h"

using namespace xkrnl;

TEST_CASE("RtlInitAnsiString and RtlEqualString") {
    KernelFixture f;
    STRING a{}, b{};
    RtlInitAnsiString(&a, "Media");
    CHECK(a.Length == 5);
    CHECK(a.MaximumLength == 6);   // counts the terminating NUL
    RtlInitAnsiString(&b, "MEDIA");
    CHECK(RtlEqualString(&a, &b, TRUE) == TRUE);
    CHECK(RtlEqualString(&a, &b, FALSE) == FALSE);
    STRING empty{};
    RtlInitAnsiString(&empty, nullptr);
    CHECK(empty.Length == 0);
    CHECK(empty.Buffer == nullptr);
}

TEST_CASE("RtlCompareMemoryUlong counts the bytes before the first mismatch") {
    KernelFixture f;
    const uint32_t words[4] = {0x11111111, 0x11111111, 0x22222222, 0x11111111};
    CHECK(RtlCompareMemoryUlong(const_cast<uint32_t*>(words), sizeof words, 0x11111111) == 8);
    CHECK(RtlCompareMemoryUlong(const_cast<uint32_t*>(words), 8, 0x11111111) == 8);
}

TEST_CASE("RtlTimeToTimeFields and RtlTimeFieldsToTime convert both ways") {
    KernelFixture f;
    LARGE_INTEGER epoch{0};
    TIME_FIELDS t{};
    RtlTimeToTimeFields(&epoch, &t);
    CHECK(t.Year == 1601);
    CHECK(t.Month == 1);
    CHECK(t.Day == 1);
    CHECK(t.Weekday == 1);   // 1601-01-01 was a Monday

    LARGE_INTEGER unix_epoch{detail::kUnixEpochIn100ns};
    RtlTimeToTimeFields(&unix_epoch, &t);
    CHECK(t.Year == 1970);
    CHECK(t.Weekday == 4);   // a Thursday

    TIME_FIELDS leap{2000, 2, 29, 12, 34, 56, 789, 0};
    LARGE_INTEGER time{};
    REQUIRE(RtlTimeFieldsToTime(&leap, &time) == TRUE);
    TIME_FIELDS back{};
    RtlTimeToTimeFields(&time, &back);
    CHECK(back.Year == 2000);
    CHECK(back.Month == 2);
    CHECK(back.Day == 29);
    CHECK(back.Hour == 12);
    CHECK(back.Minute == 34);
    CHECK(back.Second == 56);
    CHECK(back.Milliseconds == 789);
    CHECK(back.Weekday == 2);   // a Tuesday

    TIME_FIELDS bad{2001, 2, 29, 0, 0, 0, 0, 0};   // 2001 is not a leap year
    CHECK(RtlTimeFieldsToTime(&bad, &time) == FALSE);
}

TEST_CASE("RtlNtStatusToDosError maps the statuses the kernel returns") {
    KernelFixture f;
    CHECK(RtlNtStatusToDosError(STATUS_SUCCESS) == 0);
    CHECK(RtlNtStatusToDosError(STATUS_OBJECT_NAME_NOT_FOUND) == 2);    // ERROR_FILE_NOT_FOUND
    CHECK(RtlNtStatusToDosError(STATUS_OBJECT_PATH_NOT_FOUND) == 3);    // ERROR_PATH_NOT_FOUND
    CHECK(RtlNtStatusToDosError(STATUS_NO_MORE_FILES) == 18);           // ERROR_NO_MORE_FILES
    CHECK(RtlNtStatusToDosError(STATUS_END_OF_FILE) == 38);             // ERROR_HANDLE_EOF
    CHECK(RtlNtStatusToDosError(STATUS_MEDIA_WRITE_PROTECTED) == 19);   // ERROR_WRITE_PROTECT
    CHECK(RtlNtStatusToDosError(NTSTATUS(0xC0001234)) == 317);          // ERROR_MR_MID_NOT_FOUND
}

TEST_CASE("critical sections: recursion, and mutual exclusion between two threads") {
    KernelFixture f;
    RTL_CRITICAL_SECTION cs{};
    RtlInitializeCriticalSection(&cs);
    CHECK(cs.LockCount == -1);
    RtlEnterCriticalSection(&cs);
    RtlEnterCriticalSection(&cs);   // the owner may enter again
    CHECK(cs.RecursionCount == 2);
    RtlLeaveCriticalSection(&cs);
    RtlLeaveCriticalSection(&cs);
    CHECK(cs.LockCount == -1);
    CHECK(cs.OwningThread == nullptr);

    int counter = 0;
    auto work = [&] {
        for (int i = 0; i < 20000; ++i) {
            RtlEnterCriticalSection(&cs);
            const int seen = counter;
            counter = seen + 1;   // a lost update would show up if two threads were inside at once
            RtlLeaveCriticalSection(&cs);
        }
    };
    std::thread a(work), b(work);
    a.join();
    b.join();
    CHECK(counter == 40000);
    CHECK(cs.LockCount == -1);
}

TEST_CASE("a critical section blocks a second thread until the owner leaves") {
    KernelFixture f;
    RTL_CRITICAL_SECTION cs{};
    RtlInitializeCriticalSection(&cs);
    RtlEnterCriticalSection(&cs);

    std::atomic<bool> second_got_it{false};
    std::thread second([&] {
        RtlEnterCriticalSection(&cs);
        second_got_it = true;
        RtlLeaveCriticalSection(&cs);
    });
    // The second thread has counted itself as a waiter (LockCount 1) once it is blocked on the event.
    while (*static_cast<volatile LONG*>(&cs.LockCount) < 1) std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    CHECK(second_got_it == false);   // still held by this thread
    RtlLeaveCriticalSection(&cs);
    second.join();
    CHECK(second_got_it == true);
    CHECK(cs.LockCount == -1);
    CHECK(cs.OwningThread == nullptr);
}
