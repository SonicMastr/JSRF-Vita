// Calls no other test reaches: cancelling a timer, the cycle counts and TerminateProcess.
#include <sys/wait.h>
#include <unistd.h>
#include <windows.h>

#include "doctest.h"

extern "C" unsigned long long jet2_rdtsc(void);  // as the port's intrin.h declares it

TEST_CASE("a cancelled timer does not fire") {
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_MANUAL_RESET, TIMER_ALL_ACCESS);
    LARGE_INTEGER due;
    due.QuadPart = -20 * 10000;  // 20 ms
    REQUIRE(SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE) == TRUE);
    CHECK(CancelWaitableTimer(timer) == TRUE);
    CHECK(WaitForSingleObject(timer, 60) == WAIT_TIMEOUT);
    CloseHandle(timer);
}

TEST_CASE("a thread's cycles grow with its work, in __rdtsc's unit") {
    ULONG64 before = 0, after = 0;
    REQUIRE(QueryThreadCycleTime(GetCurrentThread(), &before) == TRUE);
    const unsigned long long start = jet2_rdtsc();
    volatile unsigned sum = 0;
    while (jet2_rdtsc() - start < 30000ull * 444) sum = sum + 1;  // 30 ms of work
    REQUIRE(QueryThreadCycleTime(GetCurrentThread(), &after) == TRUE);
    const unsigned long long elapsed = jet2_rdtsc() - start;
    CHECK(after > before);
    // Run time is never more than the time that passed (a clock tick of slack).
    CHECK(after - before <= elapsed + 10000ull * 444);
}

TEST_CASE("TerminateProcess ends this process, and refuses another") {
    CHECK(TerminateProcess((HANDLE)(intptr_t)0x1234, 1) == FALSE);
    CHECK(GetLastError() == ERROR_INVALID_HANDLE);
    const pid_t child = fork();
    if (child == 0) {
        TerminateProcess(GetCurrentProcess(), 9);
        _exit(99);
    }
    int status = 0;
    waitpid(child, &status, 0);
    CHECK((WIFEXITED(status) && WEXITSTATUS(status) == 9));
}
