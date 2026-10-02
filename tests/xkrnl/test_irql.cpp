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

TEST_CASE("only raising to a higher IRQL and lowering to a lower one are valid (checked NT builds bugcheck otherwise)") {
    // The kernel aborts on an invalid change (like the lock-order check), which a test cannot survive, so the
    // rule is tested as a predicate; ke_irql.cpp applies it.
    CHECK(detail::is_valid_raise(PASSIVE_LEVEL, DISPATCH_LEVEL));
    CHECK(detail::is_valid_raise(DISPATCH_LEVEL, DISPATCH_LEVEL));   // same level: allowed, nothing changes
    CHECK_FALSE(detail::is_valid_raise(DISPATCH_LEVEL, APC_LEVEL));
    CHECK(detail::is_valid_lower(DISPATCH_LEVEL, PASSIVE_LEVEL));
    CHECK(detail::is_valid_lower(APC_LEVEL, APC_LEVEL));
    CHECK_FALSE(detail::is_valid_lower(PASSIVE_LEVEL, DISPATCH_LEVEL));
}

TEST_CASE("the dispatch lock is held across nested raises until IRQL drops below DISPATCH_LEVEL") {
    KernelFixture f;
    detail::ThreadContext& t = detail::current_thread();
    std::atomic<bool> other_got_there{false};
    REQUIRE(KfRaiseIrql(DISPATCH_LEVEL) == PASSIVE_LEVEL);
    REQUIRE(KfRaiseIrql(0x1C) == DISPATCH_LEVEL);
    std::thread other([&] {
        KfRaiseIrql(DISPATCH_LEVEL);
        other_got_there = true;
        KfLowerIrql(PASSIVE_LEVEL);
    });
    KfLowerIrql(DISPATCH_LEVEL);   // still at DISPATCH_LEVEL: the lock stays
    CHECK(t.kpcr[kpcr_off::Irql] == DISPATCH_LEVEL);
    xplat_sleep_ns(50'000'000);
    CHECK_FALSE(other_got_there);
    KfLowerIrql(PASSIVE_LEVEL);
    other.join();
    CHECK(other_got_there);
}
