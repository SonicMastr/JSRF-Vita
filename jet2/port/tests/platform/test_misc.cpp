// Calls no other test reaches: the cycle counts and TerminateProcess.
#include <sys/wait.h>
#include <unistd.h>
#include <windows.h>

#include "doctest.h"

extern "C" unsigned long long jet2_rdtsc(void);  // as the port's intrin.h declares it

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
