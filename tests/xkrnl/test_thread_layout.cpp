// xkrnl's thread roles (spec M18-D5): with a placement policy, every host thread the kernel creates is placed by its
// role (the game thread by its start routine, the other guest threads, the timer/DPC thread, the tick thread), and a
// guest thread's priority changes go through the policy too; the guest still reads its Xbox increment. Without a
// policy nothing changes: today's four levels and no mask.
#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/status.h>
#include <xkrnl/thread_layout.h>
#include <xplat/xplat.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <utility>
#include <vector>

#include "kernel_fixture.h"
#include "kernel_state.h"

using namespace xkrnl;

namespace {

std::mutex g_calls_lock;
std::vector<std::pair<HostThreadRole, int32_t>> g_calls;

xplat_placement recording_policy(HostThreadRole role, int32_t increment) {
    {
        const std::lock_guard<std::mutex> lock(g_calls_lock);
        g_calls.emplace_back(role, increment);
    }
    xplat_placement p{};
    p.vita_priority = 160;
    p.desktop_level = XPLAT_PRIORITY_NORMAL;
    return p;
}

std::vector<std::pair<HostThreadRole, int32_t>> calls() {
    const std::lock_guard<std::mutex> lock(g_calls_lock);
    return g_calls;
}

bool called(HostThreadRole role, int32_t increment) {
    const auto c = calls();
    return std::find(c.begin(), c.end(), std::make_pair(role, increment)) != c.end();
}

// Installed for one test; removed again even when a check fails.
struct PolicyScope {
    explicit PolicyScope(uint32_t game_start) {
        {
            const std::lock_guard<std::mutex> lock(g_calls_lock);
            g_calls.clear();
        }
        set_placement_policy(&recording_policy, game_start);
    }
    ~PolicyScope() { set_placement_policy(nullptr, 0); }
};

std::atomic<int> g_query{99};
std::atomic<bool> g_done{false};

void XBOXAPI game_routine(PVOID) {
    g_done = true;
}

// Lowers itself as CRI's ADX server does (Xbox -15, THREAD_PRIORITY_IDLE), then reads its increment back.
void XBOXAPI lowers_itself(PVOID) {
    const PVOID self = xmem::guest(detail::current_thread().kthread);   // the thread's KTHREAD, as the guest names it
    KeSetBasePriorityThread(self, -15);
    g_query = int(KeQueryBasePriorityThread(self));
    g_done = true;
}

void run_and_wait(PKSTART_ROUTINE routine) {
    g_done = false;
    HANDLE thread = 0;
    REQUIRE(PsCreateSystemThreadEx(g(&thread), 0, 0, 0, nullptr, routine, 0, FALSE, FALSE, 0) == STATUS_SUCCESS);
    LARGE_INTEGER five_seconds;
    five_seconds.QuadPart = -50'000'000;
    REQUIRE(NtWaitForSingleObject(thread, FALSE, g(&five_seconds)) == STATUS_WAIT_0);
    NtClose(thread);
    CHECK(g_done);
}

}  // namespace

TEST_CASE("M18-D5: with a policy the game thread is placed as the game, other guest threads as guests") {
    const PKSTART_ROUTINE game = test_support::routine<&game_routine>();
    PolicyScope scope(game);
    KernelFixture f;
    run_and_wait(game);
    CHECK(called(HostThreadRole::Game, 0));   // created with the game's placement at its starting increment
    run_and_wait(test_support::routine<&lowers_itself>());
    CHECK(called(HostThreadRole::Guest, 0));
    // A guest thread's own priority change asks the policy for its role at the new increment; the guest still reads
    // its Xbox increment (the host level is not guest-visible).
    CHECK(called(HostThreadRole::Guest, -15));
    CHECK(g_query == -15);
}

TEST_CASE("M19-D2: with a policy the thread whose start set_draw_start_routine names is placed as the draw thread") {
    PolicyScope scope(0);
    const PKSTART_ROUTINE draw = test_support::routine<&game_routine>();
    set_draw_start_routine(uint32_t(draw));
    KernelFixture f;
    run_and_wait(draw);
    set_draw_start_routine(0);
    CHECK(called(HostThreadRole::Draw, 0));
    CHECK_FALSE(called(HostThreadRole::Guest, 0));
}

TEST_CASE("M18-D5: with a policy the timer/DPC and tick threads are placed by their roles") {
    PolicyScope scope(0);
    KernelFixture f;
    f.kernel->start_services();
    CHECK(called(HostThreadRole::Dpc, 0));
    CHECK(called(HostThreadRole::Tick, 0));
}

TEST_CASE("M18-D5: without a policy no placement is asked for, and the increment still reads back") {
    set_placement_policy(nullptr, 0);
    {
        const std::lock_guard<std::mutex> lock(g_calls_lock);
        g_calls.clear();
    }
    KernelFixture f;
    f.kernel->start_services();
    run_and_wait(test_support::routine<&lowers_itself>());
    CHECK(g_query == -15);
    CHECK(calls().empty());
}
