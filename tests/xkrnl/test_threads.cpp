#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/kpcr.h>
#include <xkrnl/status.h>
#include <xplat/xplat.h>

#include <atomic>
#include <cstring>
#include <string>

#include "kernel_fixture.h"
#include "kernel_state.h"

using namespace xkrnl;

namespace {

std::atomic<int> g_runs{0};
std::atomic<uintptr_t> g_context{0};
std::atomic<uint32_t> g_unique_thread{0};

void XBOXAPI record_run(PVOID context) {
    g_context = uintptr_t(context);
    uint32_t id = 0;
    std::memcpy(&id, detail::current_thread().kthread + kthread_off::UniqueThread, 4);
    g_unique_thread = id;
    ++g_runs;
}

// Stands in for XAPI's thread startup (0x00147EBB): calls the routine, then ends the thread with
// PsTerminateSystemThread, which never returns.
void XBOXAPI fake_xapi_startup(PKSTART_ROUTINE routine, PVOID context) {
    routine(context);
    PsTerminateSystemThread(0x1234);
}

// A start routine that raises to DISPATCH_LEVEL (taking the dispatch lock) and returns without lowering.
void XBOXAPI raise_and_return(PVOID) {
    KeRaiseIrqlToDpcLevel();
}

OBJECT_TYPE* thread_type(KernelFixture& f) {
    return static_cast<OBJECT_TYPE*>(f.kernel->data_export(259));   // PsThreadObjectType
}

struct LogCapture {
    static std::string& text() {
        static std::string s;
        return s;
    }
    static void hook(LogLevel level, const char* message) {
        if (level == LogLevel::Error) {
            text() += message;
            text() += '\n';
        }
    }
};

}  // namespace

TEST_CASE("PsCreateSystemThreadEx runs StartRoutine through SystemRoutine, and the thread object signals on exit") {
    KernelFixture f;
    g_runs = 0;
    HANDLE thread = nullptr;
    HANDLE id = nullptr;
    int marker = 0;
    REQUIRE(PsCreateSystemThreadEx(&thread, 0, 0x10000, 0x14, &id, &record_run, &marker, FALSE, FALSE,
                                   &fake_xapi_startup) == STATUS_SUCCESS);
    CHECK(id != nullptr);
    CHECK(uintptr_t(id) % 4 == 0);
    LARGE_INTEGER five_seconds = relative_ms(5000);
    REQUIRE(NtWaitForSingleObject(thread, FALSE, &five_seconds) == STATUS_WAIT_0);
    CHECK(g_runs == 1);
    CHECK(g_context == uintptr_t(&marker));
    CHECK(g_unique_thread == uint32_t(uintptr_t(id)));   // ETHREAD.UniqueThread is the id the caller got back

    // The thread is gone, but its object lives on while the handle is open.
    PVOID body = nullptr;
    REQUIRE(ObReferenceObjectByHandle(thread, thread_type(f), &body) == STATUS_SUCCESS);
    CHECK(static_cast<DISPATCHER_HEADER*>(body)->Type == ThreadObject);
    CHECK(static_cast<DISPATCHER_HEADER*>(body)->SignalState == 1);
    ObfDereferenceObject(body);
    CHECK(NtClose(thread) == STATUS_SUCCESS);
}

TEST_CASE("without a SystemRoutine the StartRoutine runs directly, and returning ends the thread") {
    KernelFixture f;
    g_runs = 0;
    HANDLE thread = nullptr;
    REQUIRE(PsCreateSystemThreadEx(&thread, 0, 0, 0, nullptr, &record_run, nullptr, FALSE, FALSE, nullptr) ==
            STATUS_SUCCESS);
    LARGE_INTEGER five_seconds = relative_ms(5000);
    REQUIRE(NtWaitForSingleObject(thread, FALSE, &five_seconds) == STATUS_WAIT_0);
    CHECK(g_runs == 1);
    NtClose(thread);
}

TEST_CASE("a suspended thread starts when its suspend count reaches zero (ruling R5)") {
    KernelFixture f;
    g_runs = 0;
    HANDLE thread = nullptr;
    REQUIRE(PsCreateSystemThreadEx(&thread, 0, 0, 0, nullptr, &record_run, nullptr, TRUE, FALSE, nullptr) ==
            STATUS_SUCCESS);
    xplat_sleep_ns(50'000'000);
    CHECK(g_runs == 0);
    ULONG previous = 99;
    CHECK(NtSuspendThread(thread, &previous) == STATUS_SUCCESS);   // not started yet: the count goes up
    CHECK(previous == 1);
    CHECK(NtResumeThread(thread, &previous) == STATUS_SUCCESS);
    CHECK(previous == 2);
    xplat_sleep_ns(50'000'000);
    CHECK(g_runs == 0);   // still suspended once
    CHECK(NtResumeThread(thread, &previous) == STATUS_SUCCESS);
    CHECK(previous == 1);
    LARGE_INTEGER five_seconds = relative_ms(5000);
    REQUIRE(NtWaitForSingleObject(thread, FALSE, &five_seconds) == STATUS_WAIT_0);
    CHECK(g_runs == 1);
    NtClose(thread);
}

TEST_CASE("NtCurrentThread and the priority calls work on the calling thread") {
    KernelFixture f;
    PVOID self = nullptr;
    REQUIRE(ObReferenceObjectByHandle(detail::current_thread_handle(), thread_type(f), &self) == STATUS_SUCCESS);
    CHECK(self == detail::current_thread().kthread);
    CHECK(KeSetBasePriorityThread(self, 2) == 0);   // THREAD_PRIORITY_HIGHEST
    CHECK(KeQueryBasePriorityThread(self) == 2);
    CHECK(KeSetBasePriorityThread(self, 0) == 2);
    CHECK(KeSetDisableBoostThread(self, 1) == 0);
    CHECK(KeSetDisableBoostThread(self, 0) == 1);
    ObfDereferenceObject(self);
}

TEST_CASE("a guest thread that exits at DISPATCH_LEVEL is lowered, so the dispatch lock is released") {
    LogCapture::text().clear();
    HostHooks hooks;
    hooks.log = &LogCapture::hook;
    KernelFixture f(hooks);
    HANDLE thread = nullptr;
    REQUIRE(PsCreateSystemThreadEx(&thread, 0, 0, 0, nullptr, &raise_and_return, nullptr, FALSE, FALSE, nullptr) ==
            STATUS_SUCCESS);
    LARGE_INTEGER five_seconds = relative_ms(5000);
    REQUIRE(NtWaitForSingleObject(thread, FALSE, &five_seconds) == STATUS_WAIT_0);
    // The exit path lowers the IRQL before it signals the thread object, so the dispatch lock is free by now.
    // If it were not, raising below would block forever (the test would hang).
    const KIRQL old = KeRaiseIrqlToDpcLevel();
    CHECK(old == 0);
    KfLowerIrql(old);
    CHECK(LogCapture::text().find("exited at IRQL 2") != std::string::npos);
    NtClose(thread);
}

TEST_CASE("ThreadManager::find stops returning a thread once it has ended") {
    KernelFixture f;
    HANDLE thread = nullptr;
    REQUIRE(PsCreateSystemThreadEx(&thread, 0, 0, 0, nullptr, &record_run, nullptr, FALSE, FALSE, nullptr) ==
            STATUS_SUCCESS);
    PVOID body = nullptr;
    REQUIRE(ObReferenceObjectByHandle(thread, thread_type(f), &body) == STATUS_SUCCESS);
    LARGE_INTEGER five_seconds = relative_ms(5000);
    REQUIRE(NtWaitForSingleObject(thread, FALSE, &five_seconds) == STATUS_WAIT_0);
    detail::state().dispatcher.lock();   // find() is used under the dispatcher lock (see ps_thread.cpp)
    CHECK(detail::state().threads.find(body) == nullptr);
    detail::state().dispatcher.unlock();
    CHECK(KeQueryBasePriorityThread(body) == 0);   // an ended thread reads as 0 instead of crashing
    ObfDereferenceObject(body);
    NtClose(thread);
}
