// The two reservations main() makes first thing (spec M4b-D2, D12): the guest arena and the kernel-state slot, and the
// rule that a deterministic run refuses to start without them.
#include <doctest/doctest.h>
#include <xplat/xplat.h>

#include <string>

#include "guest_arena.h"

using namespace host;

TEST_CASE("the kernel-state slot is reserved at its fixed address, once, and is refused when taken") {
    const KernelStateSlot first = reserve_kernel_state_slot();
    if (!first.fixed) {
        MESSAGE("0x0F000000 is not free in this test process; skipped");
        return;
    }
    CHECK(uintptr_t(first.base) == kKernelStateSlotBase);
    CHECK(first.size == kKernelStateSlotBytes);
    // A second reservation of the same range fails: no fallback address, no heap, just "not fixed".
    const KernelStateSlot second = reserve_kernel_state_slot();
    CHECK_FALSE(second.fixed);
    CHECK(second.base == nullptr);
    CHECK(second.size == 0);
    xplat_vm_release(first.base);
    const KernelStateSlot third = reserve_kernel_state_slot();
    CHECK(third.fixed);
    if (third.fixed) xplat_vm_release(third.base);
}

TEST_CASE("a deterministic run is refused without the fixed arena or the kernel-state slot") {
    GuestArenaReservation arena;
    arena.base = reinterpret_cast<void*>(kGuestArenaBase);
    arena.size = kGuestArenaBytes;
    arena.fixed = true;
    KernelStateSlot slot;
    slot.base = reinterpret_cast<void*>(kKernelStateSlotBase);
    slot.size = kKernelStateSlotBytes;
    slot.fixed = true;
    CHECK_FALSE(deterministic_refusal(arena, slot).has_value());

    KernelStateSlot missing;   // main() could not reserve 0x0F000000
    const std::optional<std::string> no_slot = deterministic_refusal(arena, missing);
    REQUIRE(no_slot.has_value());
    CHECK(no_slot->find("kernel state slot") != std::string::npos);
    CHECK(no_slot->find("0x0F000000") != std::string::npos);

    GuestArenaReservation moved = arena;
    moved.fixed = false;
    const std::optional<std::string> no_arena = deterministic_refusal(moved, slot);
    REQUIRE(no_arena.has_value());
    CHECK(no_arena->find("guest arena") != std::string::npos);
    CHECK(no_arena->find("0x10000000") != std::string::npos);

    // Both missing: the arena is named first (the log's arena: lines come first too).
    const std::optional<std::string> neither = deterministic_refusal(moved, missing);
    REQUIRE(neither.has_value());
    CHECK(neither->find("guest arena") != std::string::npos);
}
