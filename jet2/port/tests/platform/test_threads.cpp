// CreateThread and what the game does with threads: exit codes, joins, suspension, priorities and placement.
#include <string>
#include <jet2_platform.h>

#include <process.h>
#include <windows.h>

#include <atomic>

#include "doctest.h"

using jet2::Role;

namespace {

std::atomic<int> g_ran{0};

DWORD add_parameter(void* parameter) {
    g_ran += *static_cast<int*>(parameter);
    return 42;
}

DWORD report_id(void* parameter) {
    *static_cast<DWORD*>(parameter) = GetCurrentThreadId();
    return 0;
}

DWORD leave_early(void*) {
    ExitThread(0xf0000001u);
}

DWORD wait_on(void* parameter) {
    return WaitForSingleObject(static_cast<HANDLE>(parameter), INFINITE);
}

void join(HANDLE thread) {
    CHECK(WaitForSingleObject(thread, 5000) == WAIT_OBJECT_0);
    CloseHandle(thread);
}

DWORD exit_code(HANDLE thread) {
    DWORD code = 0;
    CHECK(GetExitCodeThread(thread, &code) == TRUE);
    return code;
}

}  // namespace

// The game's thread routines, by the names the platform finds them under (src/game_threads.cpp).
DWORD EventThreadProc(void* parameter) { return wait_on(parameter); }
extern "C" void adxm_mwidle_proc(void) {}

TEST_CASE("a thread runs with its parameter, and its handle signals when it ends") {
    g_ran = 0;
    int amount = 7;
    DWORD id = 0;
    HANDLE thread = CreateThread(nullptr, 0, add_parameter, &amount, 0, &id);
    REQUIRE(thread != nullptr);
    CHECK(id != 0);
    CHECK(WaitForSingleObject(thread, 5000) == WAIT_OBJECT_0);
    CHECK(g_ran == 7);
    CHECK(exit_code(thread) == 42);
    CHECK(GetThreadId(thread) == id);
    CloseHandle(thread);
}

TEST_CASE("a running thread's exit code is STILL_ACTIVE") {
    HANDLE release = CreateEventA(nullptr, TRUE, FALSE, nullptr);
    HANDLE thread = CreateThread(nullptr, 0, wait_on, release, 0, nullptr);
    Sleep(10);
    CHECK(exit_code(thread) == STILL_ACTIVE);
    CHECK(WaitForSingleObject(thread, 0) == WAIT_TIMEOUT);
    SetEvent(release);
    join(thread);
    CloseHandle(release);
}

TEST_CASE("a thread learns its own id") {
    DWORD seen = 0, id = 0;
    HANDLE thread = CreateThread(nullptr, 0, report_id, &seen, 0, &id);
    join(thread);
    CHECK(seen == id);
    CHECK(seen != GetCurrentThreadId());
}

TEST_CASE("ExitThread ends the thread with its code") {
    HANDLE thread = CreateThread(nullptr, 0, leave_early, nullptr, 0, nullptr);
    CHECK(WaitForSingleObject(thread, 5000) == WAIT_OBJECT_0);
    CHECK(exit_code(thread) == 0xf0000001u);
    CloseHandle(thread);
}

TEST_CASE("_beginthreadex is CreateThread") {
    g_ran = 0;
    static int three = 3;
    unsigned id = 0;
    HANDLE thread = (HANDLE)_beginthreadex(
        nullptr, 0, [](void* p) -> unsigned { return add_parameter(p); }, &three, 0, &id);
    join(thread);
    CHECK(g_ran == 3);
}

TEST_CASE("CREATE_SUSPENDED runs nothing until resumed") {
    g_ran = 0;
    int one = 1;
    HANDLE thread = CreateThread(nullptr, 0, add_parameter, &one, CREATE_SUSPENDED, nullptr);
    Sleep(20);
    CHECK(g_ran == 0);
    CHECK(ResumeThread(thread) == 1);
    join(thread);
    CHECK(g_ran == 1);
}

namespace {
struct SelfSuspend {
    HANDLE ready = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    std::atomic<bool> resumed{false};
    DWORD previous = 99;
};
DWORD suspend_myself(void* parameter) {
    SelfSuspend& state = *static_cast<SelfSuspend*>(parameter);
    SetEvent(state.ready);
    state.previous = SuspendThread(GetCurrentThread());
    state.resumed = true;
    return 0;
}
}  // namespace

TEST_CASE("a thread can suspend itself until another resumes it") {
    SelfSuspend state;
    HANDLE thread = CreateThread(nullptr, 0, suspend_myself, &state, 0, nullptr);
    CHECK(WaitForSingleObject(state.ready, 1000) == WAIT_OBJECT_0);
    Sleep(20);
    CHECK_FALSE(state.resumed);
    CHECK(ResumeThread(thread) == 1);
    join(thread);
    CHECK(state.resumed);
    CHECK(state.previous == 0);
    CloseHandle(state.ready);
}

namespace {
struct Gate {
    HANDLE go = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    std::atomic<bool> finished{false};
};
DWORD suspend_after_go(void* parameter) {
    Gate& gate = *static_cast<Gate*>(parameter);
    WaitForSingleObject(gate.go, INFINITE);
    SuspendThread(GetCurrentThread());
    gate.finished = true;
    return 0;
}
}  // namespace

TEST_CASE("resuming a thread that is not suspended does nothing") {
    Gate gate;
    HANDLE thread = CreateThread(nullptr, 0, suspend_after_go, &gate, 0, nullptr);
    Sleep(10);
    CHECK(ResumeThread(thread) == 0);  // Windows does not remember it
    SetEvent(gate.go);
    Sleep(20);
    CHECK_FALSE(gate.finished);
    CHECK(ResumeThread(thread) == 1);
    join(thread);
    CloseHandle(gate.go);
}

namespace {
struct Counter {
    std::atomic<int> count{0};
    std::atomic<bool> stop{false};
};
DWORD count_up(void* parameter) {
    Counter& counter = *static_cast<Counter*>(parameter);
    while (!counter.stop) {
        ++counter.count;
        Sleep(1);
    }
    return 0;
}
}  // namespace

TEST_CASE("a suspended thread stops at its next wait and goes on when resumed") {
    Counter counter;
    HANDLE thread = CreateThread(nullptr, 0, count_up, &counter, 0, nullptr);
    Sleep(20);
    CHECK(SuspendThread(thread) == 0);
    Sleep(20);
    const int stopped_at = counter.count;
    Sleep(30);
    CHECK(counter.count == stopped_at);
    CHECK(ResumeThread(thread) == 1);
    Sleep(30);
    CHECK(counter.count > stopped_at);
    counter.stop = true;
    join(thread);
}

TEST_CASE("a suspended waiter leaves an auto-reset event for others") {
    HANDLE event = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    HANDLE thread = CreateThread(nullptr, 0, wait_on, event, 0, nullptr);
    Sleep(20);
    SuspendThread(thread);
    SetEvent(event);
    CHECK(WaitForSingleObject(event, 100) == WAIT_OBJECT_0);
    ResumeThread(thread);
    CHECK(WaitForSingleObject(thread, 20) == WAIT_TIMEOUT);
    SetEvent(event);
    join(thread);
    CloseHandle(event);
}

TEST_CASE("waiting for a thread or an event, as CThread does") {
    HANDLE release = CreateEventA(nullptr, TRUE, FALSE, nullptr);
    HANDLE done = CreateEventA(nullptr, TRUE, FALSE, nullptr);
    HANDLE thread = CreateThread(nullptr, 0, wait_on, release, 0, nullptr);
    HANDLE both[2] = {thread, done};
    CHECK(WaitForMultipleObjects(2, both, FALSE, 10) == WAIT_TIMEOUT);
    SetEvent(done);
    CHECK(WaitForMultipleObjects(2, both, FALSE, 10) == WAIT_OBJECT_0 + 1);
    ResetEvent(done);
    SetEvent(release);
    CHECK(WaitForMultipleObjects(2, both, FALSE, INFINITE) == WAIT_OBJECT_0);
    join(thread);
    CloseHandle(release);
    CloseHandle(done);
}

TEST_CASE("a mutex left by an ended thread is abandoned") {
    static HANDLE mutex;
    mutex = CreateMutexA(nullptr, FALSE, nullptr);
    HANDLE thread = CreateThread(
        nullptr, 0,
        [](void*) -> DWORD {
            WaitForSingleObject(mutex, INFINITE);
            return 0;
        },
        nullptr, 0, nullptr);
    join(thread);
    CHECK(WaitForSingleObject(mutex, 100) == WAIT_ABANDONED_0);
    CHECK(ReleaseMutex(mutex) == TRUE);
    CHECK(WaitForSingleObject(mutex, 100) == WAIT_OBJECT_0);
    ReleaseMutex(mutex);
    CloseHandle(mutex);
}

namespace {
std::atomic<DWORD> g_apc_thread{0};
void note_thread(ULONG_PTR) { g_apc_thread = GetCurrentThreadId(); }
DWORD sleep_alertably(void*) { return SleepEx(5000, TRUE); }
}  // namespace

TEST_CASE("an APC queued to another thread runs there") {
    g_apc_thread = 0;
    DWORD id = 0;
    HANDLE thread = CreateThread(nullptr, 0, sleep_alertably, nullptr, 0, &id);
    CHECK(QueueUserAPC(note_thread, thread, 0) != 0);
    CHECK(WaitForSingleObject(thread, 5000) == WAIT_OBJECT_0);
    CHECK(g_apc_thread == id);
    CHECK(exit_code(thread) == WAIT_IO_COMPLETION);
    CloseHandle(thread);
}

TEST_CASE("threads are placed by their start routine") {
    jet2::register_game_threads();
    HANDLE never = CreateEventA(nullptr, TRUE, TRUE, nullptr);
    HANDLE worker = CreateThread(nullptr, 0, EventThreadProc, never, 0, nullptr);
    HANDLE idle = CreateThread(nullptr, 0, (LPTHREAD_START_ROUTINE)adxm_mwidle_proc, nullptr, CREATE_SUSPENDED, nullptr);
    HANDLE plain = CreateThread(nullptr, 0, wait_on, never, 0, nullptr);
    CHECK(jet2::role_of(worker) == Role::Worker);
    CHECK(jet2::role_of(idle) == Role::AdxIdle);
    CHECK(jet2::role_of(plain) == Role::Unknown);
    ResumeThread(idle);
    join(worker);
    join(idle);
    join(plain);
    CloseHandle(never);
}

TEST_CASE("the next thread's role can be named by its creator, once") {
    HANDLE never = CreateEventA(nullptr, TRUE, TRUE, nullptr);
    jet2::set_next_thread_role(Role::VBlank);
    HANDLE first = CreateThread(nullptr, 0, wait_on, never, 0, nullptr);
    HANDLE second = CreateThread(nullptr, 0, wait_on, never, 0, nullptr);
    CHECK(jet2::role_of(first) == Role::VBlank);
    CHECK(jet2::role_of(second) == Role::Unknown);
    join(first);
    join(second);
    CloseHandle(never);
}

TEST_CASE("every thread has a name: its creator's, its routine's, or its role's") {
    jet2::register_game_threads();
    HANDLE never = CreateEventA(nullptr, TRUE, TRUE, nullptr);
    HANDLE idle = CreateThread(nullptr, 0, (LPTHREAD_START_ROUTINE)adxm_mwidle_proc, nullptr, CREATE_SUSPENDED, nullptr);
    jet2::set_next_thread_name("save writer");
    HANDLE named = CreateThread(nullptr, 0, wait_on, never, 0, nullptr);
    jet2::set_next_thread_role(Role::VBlank);
    HANDLE vblank = CreateThread(nullptr, 0, wait_on, never, 0, nullptr);
    HANDLE plain = CreateThread(nullptr, 0, wait_on, never, 0, nullptr);
    CHECK(std::string(jet2::name_of(idle)) == "CRI ADX idle (adxm_mwidle_proc)");
    CHECK(std::string(jet2::name_of(named)) == "save writer");
    CHECK(std::string(jet2::name_of(vblank)) == "vblank");
    CHECK(std::string(jet2::name_of(plain)) == "unnamed");
    CHECK(std::string(jet2::name_of_routine(reinterpret_cast<const void*>(&adxm_mwidle_proc))) ==
          "CRI ADX idle (adxm_mwidle_proc)");
    ResumeThread(idle);
    join(idle);
    join(named);
    join(vblank);
    join(plain);
    CloseHandle(never);
}

TEST_CASE("an unnamed thread another raises to time critical is the sound mixer") {
    HANDLE release = CreateEventA(nullptr, TRUE, FALSE, nullptr);
    HANDLE thread = CreateThread(nullptr, 0, wait_on, release, 0, nullptr);
    CHECK(SetThreadPriority(thread, THREAD_PRIORITY_TIME_CRITICAL) == TRUE);
    CHECK(jet2::role_of(thread) == Role::Mixer);
    CHECK(GetThreadPriority(thread) == THREAD_PRIORITY_TIME_CRITICAL);
    SetEvent(release);
    join(thread);
    CloseHandle(release);
    // Raising itself (ADX's lock does) names nothing.
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    CHECK(jet2::role_of(GetCurrentThread()) == Role::Unknown);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
}

TEST_CASE("the calling thread can be placed") {
    jet2::place_current_thread(Role::Game);
    CHECK(jet2::role_of(GetCurrentThread()) == Role::Game);
    jet2::place_current_thread(Role::Unknown);
}

TEST_CASE("thread functions refuse other handles") {
    HANDLE event = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    DWORD code = 0;
    CHECK(GetExitCodeThread(event, &code) == FALSE);
    CHECK(SuspendThread(event) == (DWORD)-1);
    CHECK(ResumeThread(nullptr) == (DWORD)-1);
    CHECK(GetThreadPriority(event) == THREAD_PRIORITY_ERROR_RETURN);
    CloseHandle(event);
}
