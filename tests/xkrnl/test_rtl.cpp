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
    RtlInitAnsiString(g(&a), g("Media", sizeof "Media"));
    CHECK(a.Length == 5);
    CHECK(a.MaximumLength == 6);   // counts the terminating NUL
    RtlInitAnsiString(g(&b), g("MEDIA", sizeof "MEDIA"));
    CHECK(RtlEqualString(g(&a), g(&b), TRUE) == TRUE);
    CHECK(RtlEqualString(g(&a), g(&b), FALSE) == FALSE);
    STRING empty{};
    RtlInitAnsiString(g(&empty), nullptr);
    CHECK(empty.Length == 0);
    CHECK(!empty.Buffer);
}

TEST_CASE("RtlCompareMemoryUlong counts the bytes before the first mismatch") {
    KernelFixture f;
    const uint32_t words[4] = {0x11111111, 0x11111111, 0x22222222, 0x11111111};
    CHECK(RtlCompareMemoryUlong(g(words, sizeof words / 4), sizeof words, 0x11111111) == 8);
    CHECK(RtlCompareMemoryUlong(g(words, sizeof words / 4), 8, 0x11111111) == 8);
    // A full match returns the whole length.
    const uint32_t same[3] = {0xFEEEFEEE, 0xFEEEFEEE, 0xFEEEFEEE};
    CHECK(RtlCompareMemoryUlong(g(same, sizeof same / 4), sizeof same, 0xFEEEFEEE) == sizeof same);
    // A Length that is not a multiple of 4 ignores the partial ULONG at the end: 7 bytes -> one whole ULONG.
    CHECK(RtlCompareMemoryUlong(g(same, sizeof same / 4), 7, 0xFEEEFEEE) == 4);
    CHECK(RtlCompareMemoryUlong(g(same, sizeof same / 4), 3, 0xFEEEFEEE) == 0);
    CHECK(RtlCompareMemoryUlong(g(same, sizeof same / 4), 0, 0xFEEEFEEE) == 0);
}

TEST_CASE("RtlTimeToTimeFields and RtlTimeFieldsToTime convert both ways") {
    KernelFixture f;
    LARGE_INTEGER epoch{0};
    TIME_FIELDS t{};
    RtlTimeToTimeFields(g(&epoch), g(&t));
    CHECK(t.Year == 1601);
    CHECK(t.Month == 1);
    CHECK(t.Day == 1);
    CHECK(t.Weekday == 1);   // 1601-01-01 was a Monday

    LARGE_INTEGER unix_epoch{detail::kUnixEpochIn100ns};
    RtlTimeToTimeFields(g(&unix_epoch), g(&t));
    CHECK(t.Year == 1970);
    CHECK(t.Weekday == 4);   // a Thursday

    TIME_FIELDS leap{2000, 2, 29, 12, 34, 56, 789, 0};
    LARGE_INTEGER time{};
    REQUIRE(RtlTimeFieldsToTime(g(&leap), g(&time)) == TRUE);
    TIME_FIELDS back{};
    RtlTimeToTimeFields(g(&time), g(&back));
    CHECK(back.Year == 2000);
    CHECK(back.Month == 2);
    CHECK(back.Day == 29);
    CHECK(back.Hour == 12);
    CHECK(back.Minute == 34);
    CHECK(back.Second == 56);
    CHECK(back.Milliseconds == 789);
    CHECK(back.Weekday == 2);   // a Tuesday

    TIME_FIELDS bad{2001, 2, 29, 0, 0, 0, 0, 0};   // 2001 is not a leap year
    CHECK(RtlTimeFieldsToTime(g(&bad), g(&time)) == FALSE);
}

namespace {
// RtlTimeFieldsToTime takes the fields by pointer; this lets a test pass a temporary.
BOOLEAN convert(TIME_FIELDS fields, LARGE_INTEGER& time) {
    return RtlTimeFieldsToTime(g(&fields), g(&time));
}
}  // namespace

TEST_CASE("RtlTimeFieldsToTime knows the century leap-year rules") {
    KernelFixture f;
    LARGE_INTEGER time{};
    CHECK(convert(TIME_FIELDS{1900, 2, 29, 0, 0, 0, 0, 0}, time) == FALSE);   // divisible by 100, not 400
    CHECK(convert(TIME_FIELDS{2100, 2, 29, 0, 0, 0, 0, 0}, time) == FALSE);
    CHECK(convert(TIME_FIELDS{2000, 2, 29, 0, 0, 0, 0, 0}, time) == TRUE);    // divisible by 400
    CHECK(convert(TIME_FIELDS{2004, 2, 29, 0, 0, 0, 0, 0}, time) == TRUE);
    CHECK(convert(TIME_FIELDS{1900, 2, 28, 0, 0, 0, 0, 0}, time) == TRUE);
}

TEST_CASE("RtlTimeFieldsToTime rejects fields out of range") {
    KernelFixture f;
    LARGE_INTEGER time{};
    CHECK(convert(TIME_FIELDS{2000, 1, 1, 24, 0, 0, 0, 0}, time) == FALSE);   // hour
    CHECK(convert(TIME_FIELDS{2000, 1, 1, 0, 60, 0, 0, 0}, time) == FALSE);   // minute
    CHECK(convert(TIME_FIELDS{2000, 1, 1, 0, 0, 60, 0, 0}, time) == FALSE);   // second
    CHECK(convert(TIME_FIELDS{2000, 1, 1, 0, 0, 0, 1000, 0}, time) == FALSE); // milliseconds
    CHECK(convert(TIME_FIELDS{2000, 1, 1, 0, 0, -1, 0, 0}, time) == FALSE);   // negative second
    CHECK(convert(TIME_FIELDS{2000, 13, 1, 0, 0, 0, 0, 0}, time) == FALSE);   // month
    CHECK(convert(TIME_FIELDS{2000, 1, 0, 0, 0, 0, 0, 0}, time) == FALSE);    // day
    CHECK(convert(TIME_FIELDS{1600, 12, 31, 0, 0, 0, 0, 0}, time) == FALSE);  // before the epoch
    CHECK(convert(TIME_FIELDS{2000, 1, 1, 23, 59, 59, 999, 0}, time) == TRUE);
}

TEST_CASE("RtlTimeFieldsToTime rejects years whose 64-bit count would overflow") {
    // The 64-bit count of 100 ns runs out in the year 30828; the guest passes any CSHORT year (XAPI's
    // SystemTimeToFileTime, 0x001477BB, forwards the caller's SYSTEMTIME unchecked).
    KernelFixture f;
    LARGE_INTEGER time{};
    CHECK(convert(TIME_FIELDS{30827, 12, 31, 23, 59, 59, 999, 0}, time) == TRUE);
    CHECK(time.QuadPart > 0);
    CHECK(convert(TIME_FIELDS{30829, 1, 1, 0, 0, 0, 0, 0}, time) == FALSE);
    CHECK(convert(TIME_FIELDS{32767, 12, 31, 23, 59, 59, 999, 0}, time) == FALSE);
    // The last representable instant is 30828-09-14 02:48:05.477; one millisecond later does not fit.
    CHECK(convert(TIME_FIELDS{30828, 9, 14, 2, 48, 5, 477, 0}, time) == TRUE);
    CHECK(convert(TIME_FIELDS{30828, 9, 14, 2, 48, 5, 478, 0}, time) == FALSE);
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
    RTL_CRITICAL_SECTION& cs = test_support::GuestBlock::current()->object<RTL_CRITICAL_SECTION>();
    RtlInitializeCriticalSection(g(&cs));
    CHECK(cs.LockCount == -1);
    RtlEnterCriticalSection(g(&cs));
    RtlEnterCriticalSection(g(&cs));   // the owner may enter again
    CHECK(cs.RecursionCount == 2);
    RtlLeaveCriticalSection(g(&cs));
    RtlLeaveCriticalSection(g(&cs));
    CHECK(cs.LockCount == -1);
    CHECK(cs.OwningThread == 0);

    int counter = 0;
    auto work = [&] {
        for (int i = 0; i < 20000; ++i) {
            RtlEnterCriticalSection(g(&cs));
            const int seen = counter;
            counter = seen + 1;   // a lost update would show up if two threads were inside at once
            RtlLeaveCriticalSection(g(&cs));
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
    RTL_CRITICAL_SECTION& cs = test_support::GuestBlock::current()->object<RTL_CRITICAL_SECTION>();
    RtlInitializeCriticalSection(g(&cs));
    RtlEnterCriticalSection(g(&cs));

    std::atomic<bool> second_got_it{false};
    std::thread second([&] {
        RtlEnterCriticalSection(g(&cs));
        second_got_it = true;
        RtlLeaveCriticalSection(g(&cs));
    });
    // The second thread has counted itself as a waiter (LockCount 1) once it is blocked on the event.
    while (*static_cast<volatile LONG*>(&cs.LockCount) < 1) std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    CHECK(second_got_it == false);   // still held by this thread
    RtlLeaveCriticalSection(g(&cs));
    second.join();
    CHECK(second_got_it == true);
    CHECK(cs.LockCount == -1);
    CHECK(cs.OwningThread == 0);
}
