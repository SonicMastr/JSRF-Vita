// Guest memory's fixed ranges (spec M4b-D2, D12, M14-D1): the guest arena and the kernel-state slot in jsrf.exe's image
// block, and the rule that a deterministic run refuses to start without them.
#include <doctest/doctest.h>
#include <xplat/xplat.h>

#include <string>

#include "guest_arena.h"

using namespace host;

namespace {

// A stand-in for jsrf.exe's .arena section: only its bounds are read.
ImageBlock block_over(uintptr_t start, uintptr_t end) {
    return ImageBlock{reinterpret_cast<const uint8_t*>(start), reinterpret_cast<const uint8_t*>(end)};
}

}  // namespace

TEST_CASE("guest memory is one block: the XBE image, the arena at 0x02000000, then the kernel-state slot (M14-D1)") {
    CHECK(kGuestArenaBase == 0x02000000u);
    CHECK(kGuestArenaBytes == size_t(128) << 20);
    CHECK(kGuestArenaBase + kGuestArenaBytes == 0x0A000000u);
    CHECK(kKernelStateSlotBase == kGuestArenaBase + kGuestArenaBytes);
    // reserve.asm's size reaches past the slot from any start at or after the XBE's end (0x00290000).
    CHECK(0x00290000u + kImageBlockBytes == kKernelStateSlotBase + 0x100000u);
    CHECK(kKernelStateSlotBytes <= 0x100000u);
}

TEST_CASE("the image block covers a range only from its first byte to its end") {
    const ImageBlock block = block_over(0x01145000, 0x01145000 + kImageBlockBytes);
    CHECK(image_block_covers(block, kGuestArenaBase, kKernelStateSlotBase + kKernelStateSlotBytes));
    CHECK(image_block_covers(block, 0x01145000, 0x01146000));
    CHECK_FALSE(image_block_covers(block, 0x01144000, 0x01146000));
    CHECK_FALSE(image_block_covers(block, kGuestArenaBase, 0x01145000 + kImageBlockBytes + 1));
    CHECK_FALSE(image_block_covers(ImageBlock{}, kGuestArenaBase, kGuestArenaBase + 1));
}

TEST_CASE("in the image block the arena and the slot take their fixed addresses, as committed memory") {
    const ImageBlock block = block_over(0x01145000, 0x01145000 + kImageBlockBytes);
    const GuestArenaReservation arena = reserve_guest_arena(block);
    CHECK(uintptr_t(arena.base) == kGuestArenaBase);
    CHECK(arena.size == kGuestArenaBytes);
    CHECK(arena.fixed);
    CHECK(arena.committed);
    const KernelStateSlot slot = reserve_kernel_state_slot(block);
    CHECK(uintptr_t(slot.base) == kKernelStateSlotBase);
    CHECK(slot.size == kKernelStateSlotBytes);
    CHECK(slot.fixed);
}

TEST_CASE("without the image block the arena is reserved anywhere and the slot is missing") {
    const GuestArenaReservation arena = reserve_guest_arena(ImageBlock{});
    REQUIRE(arena.base != nullptr);
    CHECK(arena.size == kGuestArenaBytes);
    CHECK_FALSE(arena.fixed);
    CHECK_FALSE(arena.committed);
    xplat_vm_release(arena.base);
    const KernelStateSlot slot = reserve_kernel_state_slot(ImageBlock{});
    CHECK(slot.base == nullptr);
    CHECK_FALSE(slot.fixed);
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

    KernelStateSlot missing;   // no image block
    const std::optional<std::string> no_slot = deterministic_refusal(arena, missing);
    REQUIRE(no_slot.has_value());
    CHECK(no_slot->find("kernel state slot") != std::string::npos);
    CHECK(no_slot->find("0x0A000000") != std::string::npos);

    GuestArenaReservation moved = arena;
    moved.fixed = false;
    const std::optional<std::string> no_arena = deterministic_refusal(moved, slot);
    REQUIRE(no_arena.has_value());
    CHECK(no_arena->find("guest arena") != std::string::npos);
    CHECK(no_arena->find("0x02000000") != std::string::npos);

    // Both missing: the arena is named first (the log's arena: lines come first too).
    const std::optional<std::string> neither = deterministic_refusal(moved, missing);
    REQUIRE(neither.has_value());
    CHECK(neither->find("guest arena") != std::string::npos);
}
