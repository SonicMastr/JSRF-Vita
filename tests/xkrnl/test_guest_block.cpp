// The libraries' guest-memory test fixture (tests/support/guest_block.h, spec M14 plan Task 2).
#include <doctest/doctest.h>

#include <cstdint>

#include "guest_block.h"

using test_support::GuestBlock;

TEST_CASE("the guest block puts its scratch at guest 0x01000000 and the arena at 0x02000000, at a non-zero base") {
    const uintptr_t before = xmem::base();
    {
        GuestBlock block;
        CHECK(xmem::base() != 0);
        uint32_t* first = block.make<uint32_t>();
        CHECK(GuestBlock::addr(first) == GuestBlock::kScratchBase);
        CHECK(xmem::host<uint32_t>(GuestBlock::kScratchBase) == first);
        CHECK(*first == 0u);
        // Each allocation follows the last, aligned, and zeroed.
        uint8_t* odd = static_cast<uint8_t*>(block.bytes(3, 1));
        CHECK(GuestBlock::addr(odd) == GuestBlock::kScratchBase + 4);
        uint64_t* aligned = block.make<uint64_t>();
        CHECK(GuestBlock::addr(aligned) == GuestBlock::kScratchBase + 16);
        char* text = block.string("D:\\default.xbe");
        CHECK(std::string(text) == "D:\\default.xbe");
        CHECK(GuestBlock::ptr(text).address() == GuestBlock::addr(text));

        const xkrnl::GuestArenaRange arena = block.arena();
        CHECK(GuestBlock::addr(arena.base) == GuestBlock::kArenaBase);
        CHECK(arena.size == GuestBlock::kArenaBytes);
        CHECK_FALSE(arena.committed);

#if UINTPTR_MAX > 0xFFFFFFFFu
        // Above 4 GB, a host pointer below the block, the whole 32-bit range included, is no guest address, so it
        // cannot slip into guest memory. Not every host pointer: ASLR can put a thread's stack within 4 GB above the
        // base, and once put this test's there.
        CHECK(xmem::base() >= uintptr_t(0x100000000));
        CHECK_FALSE(xmem::guest_fits(reinterpret_cast<const void*>(uintptr_t(0x00010000))));
        CHECK_FALSE(xmem::guest_fits(reinterpret_cast<const void*>(xmem::base() - 1)));
        CHECK_FALSE(xmem::guest_fits(reinterpret_cast<const void*>(xmem::base() + uintptr_t(0x100000000))));
        CHECK(xmem::guest_fits(reinterpret_cast<const void*>(xmem::base() + uintptr_t(0xFFFFFFFF))));
#endif
    }
    CHECK(xmem::base() == before);
}
