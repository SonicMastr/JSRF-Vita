// Routines the kernel calls (spec M14-D5, D6): a host routine is reached through its id, anything else through the
// guest-call hook, which sees the routine's guest address and its dword arguments.
#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/kernel.h>
#include <xplat/xplat.h>

#include <atomic>
#include <cstdint>

#include "kernel_fixture.h"

using namespace xkrnl;

namespace {

uint32_t add_arguments(const uint32_t* args, uint32_t count) {
    uint32_t sum = 0;
    for (uint32_t i = 0; i < count; ++i) sum += args[i];
    return sum;
}

uint32_t return_seven(const uint32_t*, uint32_t) {
    return 7;
}

// What the hook below saw. The DPC runs on the kernel's DPC thread, hence atomics.
std::atomic<uint32_t> g_hook_fn{0};
std::atomic<uint32_t> g_hook_count{0};
std::atomic<uint32_t> g_hook_args[4] = {};
std::atomic<int> g_hook_calls{0};

uint32_t recording_caller(xmem::GuestAddr fn, const uint32_t* args, uint32_t count) {
    g_hook_fn = fn;
    g_hook_count = count;
    for (uint32_t i = 0; i < count && i < 4; ++i) g_hook_args[i] = args[i];
    ++g_hook_calls;
    return 0x55;
}

// Restores the build's default guest caller when a test ends, pass or fail.
struct GuestCallerScope {
    explicit GuestCallerScope(GuestCaller caller) { set_guest_caller(caller); }
    ~GuestCallerScope() { set_guest_caller(nullptr); }
};

bool wait_for_hook_calls(int n) {
    for (int i = 0; i < 200 && g_hook_calls < n; ++i) xplat_sleep_ns(5'000'000);
    return g_hook_calls >= n;
}

}  // namespace

TEST_CASE("host routines get ids no guest code address can be, one per function") {
    const xmem::GuestAddr add = host_routine(&add_arguments);
    const xmem::GuestAddr seven = host_routine(&return_seven);
    CHECK(add >= 0xFFFF0000u);
    CHECK(seven >= 0xFFFF0000u);
    CHECK(add != seven);
    CHECK(host_routine(&add_arguments) == add);   // registering again gives the same id
    CHECK(is_host_routine(add));
    CHECK_FALSE(is_host_routine(0x00148023));      // the XBE's entry point
    CHECK_FALSE(is_host_routine(0xFFFEFFFF));
}

TEST_CASE("call_routine calls a host routine by its id, with its arguments, and not the guest-call hook") {
    g_hook_calls = 0;
    GuestCallerScope hook(&recording_caller);
    const uint32_t args[3] = {1, 20, 300};
    CHECK(call_routine(host_routine(&add_arguments), args, 3) == 321);
    CHECK(call_routine(host_routine(&return_seven), nullptr, 0) == 7);
    CHECK(g_hook_calls == 0);
}

TEST_CASE("call_routine hands a guest routine to the guest-call hook with its address and arguments") {
    g_hook_calls = 0;
    GuestCallerScope hook(&recording_caller);
    const uint32_t args[2] = {0x11111111, 0x22222222};
    CHECK(call_routine(0x00123450, args, 2) == 0x55);
    CHECK(g_hook_calls == 1);
    CHECK(g_hook_fn == 0x00123450u);
    CHECK(g_hook_count == 2u);
    CHECK(g_hook_args[0] == 0x11111111u);
    CHECK(g_hook_args[1] == 0x22222222u);
}

TEST_CASE("a guest DPC goes through the guest-call hook with the KDPC's guest address and its arguments") {
    KernelFixture f;
    f.kernel->start_services();
    g_hook_calls = 0;
    GuestCallerScope hook(&recording_caller);
    KDPC& dpc = f.block.object<KDPC>();
    // A guest code address: never called here, the hook only records it.
    KeInitializeDpc(g(&dpc), 0x00123450, 0xC0DE);
    CHECK(KeInsertQueueDpc(g(&dpc), 0xA1, 0xA2) == TRUE);
    REQUIRE(wait_for_hook_calls(1));
    CHECK(g_hook_fn == 0x00123450u);
    CHECK(g_hook_count == 4u);                                       // DeferredRoutine(Dpc, Context, Arg1, Arg2)
    CHECK(g_hook_args[0] == test_support::GuestBlock::addr(&dpc));   // the KDPC's guest address, not a host pointer
    CHECK(g_hook_args[1] == 0xC0DEu);
    CHECK(g_hook_args[2] == 0xA1u);
    CHECK(g_hook_args[3] == 0xA2u);
}
