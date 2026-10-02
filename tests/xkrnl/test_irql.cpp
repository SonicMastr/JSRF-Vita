#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/kpcr.h>
#include <xplat/xplat.h>

#include <atomic>
#include <thread>

#include "kernel_fixture.h"
#include "kernel_state.h"

using namespace xkrnl;

TEST_CASE("KfRaiseIrql and KfLowerIrql keep the KPCR's Irql byte up to date") {
    KernelFixture f;
    detail::ThreadContext& t = detail::current_thread();
    CHECK(KfRaiseIrql(DISPATCH_LEVEL) == PASSIVE_LEVEL);
    CHECK(t.kpcr[kpcr_off::Irql] == DISPATCH_LEVEL);
    CHECK(KeRaiseIrqlToDpcLevel() == DISPATCH_LEVEL);   // already there: nothing changes
    KfLowerIrql(PASSIVE_LEVEL);
    CHECK(t.kpcr[kpcr_off::Irql] == PASSIVE_LEVEL);
}

TEST_CASE("only one thread at a time runs at DISPATCH_LEVEL (spec M2 §4.2)") {
    KernelFixture f;
    std::atomic<bool> other_got_there{false};
    REQUIRE(KfRaiseIrql(DISPATCH_LEVEL) == PASSIVE_LEVEL);
    std::thread other([&] {
        const KIRQL old = KfRaiseIrql(DISPATCH_LEVEL);
        other_got_there = true;
        KfLowerIrql(old);
    });
    xplat_sleep_ns(50'000'000);
    CHECK_FALSE(other_got_there);   // blocked: this thread holds the dispatch lock
    KfLowerIrql(PASSIVE_LEVEL);
    other.join();
    CHECK(other_got_there);
}
