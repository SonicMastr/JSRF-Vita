// The guest block on a native host (spec M14-D1): one reservation for guest addresses 0 to 0x0A100000, at any host
// address, with xmem's base at its start and the kernel's arena at guest 0x02000000.
#include <doctest/doctest.h>
#include <guest_memory.h>
#include <xmem/guest.h>

#include <cstdint>
#include <cstring>

// Both layouts are checked on every host (guest_memory.h's static_assert does the invariants; these pin the values the spec
// names): the PC's block is 161 MB, the Vita's 124 MB, and the XBE image (about 2.7 MB: its globals end near 0x002A0000)
// fits under the Vita's image end.
TEST_CASE("the PC and Vita guest layouts have the sizes the spec names") {
    CHECK(native::kPcLayout.arena_base == 0x02000000);
    CHECK(native::kPcLayout.arena_bytes == (size_t(128) << 20));
    CHECK(native::kPcLayout.block_end == 0x0A100000);
    CHECK(native::kVitaLayout.image_end == 0x00400000);
    CHECK(native::kVitaLayout.arena_base == 0x00400000);
    CHECK(native::kVitaLayout.arena_bytes == (size_t(120) << 20));
    CHECK(native::kVitaLayout.block_end == (124u << 20));
    CHECK(native::kVitaLayout.block_end < native::kPcLayout.block_end - (36u << 20));   // frees 37 MB
    CHECK(native::kVitaLayout.image_end > 0x00288620);   // the XBE's last section (virtual address 0x287620, 0x1000 bytes) ends before it
    CHECK(native::layout_is_valid(native::kPcLayout));
    CHECK(native::layout_is_valid(native::kVitaLayout));
    CHECK_FALSE(native::layout_is_valid({0x00400000, 0x00300000, size_t(8) << 20, 0x01000000}));   // arena inside the image
    CHECK_FALSE(native::layout_is_valid({0x00400000, 0x00400000, size_t(8) << 20, 0x00400000 + (4u << 20)}));   // arena past the block
}

TEST_CASE("a native guest block puts guest address 0 at its start and the arena at the layout's base") {
    const uintptr_t saved_base = xmem::base();
    {
        std::string err;
        native::GuestMemory memory;
        REQUIRE_MESSAGE(memory.reserve(err), err);
        CHECK(xmem::base() == reinterpret_cast<uintptr_t>(memory.base()));
        CHECK(memory.arena().base == memory.base() + native::kArenaBase);
        CHECK(memory.arena().size == native::kArenaBytes);
        CHECK_FALSE(memory.arena().committed);   // reserved: the kernel commits what it uses

        // The image area is committed on request (the XBE's sections, its header page at 0x10000) and reads as zeros.
        REQUIRE(memory.commit_image(0x00010000, 0x2000));
        const uint8_t* header = xmem::host<uint8_t>(0x00010000);
        CHECK(header[0] == 0);
        std::memcpy(xmem::host<void>(0x00010000), "XBEH", 4);
        CHECK(std::memcmp(header, "XBEH", 4) == 0);
        CHECK_FALSE(memory.commit_image(native::kImageEnd - 0x1000, 0x2000));   // past the image area, into the arena: refused
    }
    CHECK(xmem::base() == saved_base);   // released, and the base put back
}

TEST_CASE("a failed native guest reservation reports the full budget and leaves xmem unchanged") {
    const uintptr_t saved_base = xmem::base();
    static size_t requested = 0;
    requested = 0;
    native::GuestMemory memory;
    std::string err;
    CHECK_FALSE(memory.reserve(err, [](size_t bytes) -> void* { requested = bytes; return nullptr; }));
    CHECK(requested == 0x0A100000);
    CHECK(memory.base() == nullptr);
    CHECK(xmem::base() == saved_base);
    CHECK(err.find("168820736 bytes") != std::string::npos);
}
