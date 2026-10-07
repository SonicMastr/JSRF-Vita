// Spec M4b-D12: in deterministic mode the KernelState object sits in a slot the host reserved at a fixed address,
// because host code that runs on a guest thread's stack (every kernel function reads `state()`) leaves the pointer
// behind as stack residue, and a game that copies an uninitialised struct from its stack copies it into guest memory
// (survey section 10.0, 0x12160CCC). The kernel never picks the address itself: the host reserves the slot in main()
// and refuses to start a deterministic run without it.
#include <doctest/doctest.h>
#include <xkrnl/kernel.h>
#include <xplat/xplat.h>

#include <cstdint>

#include "kernel_fixture.h"
#include "kernel_state.h"

using namespace xkrnl;

namespace {

// Stands in for the host's reservation: address space, not committed, which the kernel commits what it needs of.
struct TestSlot {
    void* base = nullptr;
    TestSlot() { base = xplat_vm_reserve(nullptr, kKernelStateSlotBytes, 1); }
    ~TestSlot() {
        if (base) xplat_vm_release(base);
    }
    GuestArenaRange range() const { return GuestArenaRange{base, kKernelStateSlotBytes}; }
};

bool committed(const void* address) {
    xplat_vm_region region{};
    return xplat_vm_query(address, &region) && region.state == XPLAT_VM_COMMITTED;
}

}  // namespace

TEST_CASE("a deterministic kernel keeps its state in the slot it was given, and gives the pages back") {
    TestSlot slot;
    REQUIRE(slot.base != nullptr);
    for (int round = 0; round < 2; ++round) {   // the second kernel finds the slot as the first one left it
        Config config;
        config.deterministic = true;
        config.paced = false;
        config.state_slot = slot.range();
        {
            Kernel kernel(std::move(config), HostHooks{});
            kernel.make_current();
            CHECK(&detail::state() == slot.base);
            CHECK(detail::state().in_fixed_slot);
            CHECK(committed(slot.base));
        }
        CHECK_FALSE(committed(slot.base));   // decommitted again, the reservation stays the host's
    }
}

TEST_CASE("a deterministic kernel uses a committed slot in place and leaves it committed (spec M14-D1)") {
    // jsrf.exe's slot is image memory, committed before main() (the .arena section).
    TestSlot slot;
    REQUIRE(slot.base != nullptr);
    REQUIRE(xplat_vm_commit(slot.base, kKernelStateSlotBytes, XPLAT_VM_READ | XPLAT_VM_WRITE));
    GuestArenaRange range = slot.range();
    range.committed = true;
    Config config;
    config.deterministic = true;
    config.paced = false;
    config.state_slot = range;
    {
        Kernel kernel(std::move(config), HostHooks{});
        kernel.make_current();
        CHECK(&detail::state() == slot.base);
        CHECK(detail::state().in_fixed_slot);
    }
    CHECK(committed(slot.base));   // the image's memory stays committed: the kernel never decommits it
}

TEST_CASE("a normal-mode kernel, or one without a slot, keeps its state on the host heap") {
    TestSlot slot;
    REQUIRE(slot.base != nullptr);
    {
        Config config;   // normal mode: the host hands the slot over in both modes, only deterministic mode uses it
        config.state_slot = slot.range();
        Kernel kernel(std::move(config), HostHooks{});
        kernel.make_current();
        CHECK(&detail::state() != slot.base);
        CHECK_FALSE(detail::state().in_fixed_slot);
        CHECK_FALSE(committed(slot.base));
    }
    KernelFixture f({}, true);   // deterministic, but no slot given (unit tests): no fixed address, no failure
    CHECK_FALSE(detail::state().in_fixed_slot);
}
