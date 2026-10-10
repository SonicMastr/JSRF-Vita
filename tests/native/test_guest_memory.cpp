// The guest block on a native host (spec M14-D1): one reservation for guest addresses 0 to 0x0A100000, at any host
// address, with xmem's base at its start and the kernel's arena at guest 0x02000000.
#include <doctest/doctest.h>
#include <guest_memory.h>
#include <xmem/guest.h>

#include <cstdint>
#include <cstring>

TEST_CASE("a native guest block puts guest address 0 at its start and the arena at 0x02000000") {
    const uintptr_t saved_base = xmem::base();
    {
        std::string err;
        native::GuestMemory memory;
        REQUIRE_MESSAGE(memory.reserve(err), err);
        CHECK(xmem::base() == reinterpret_cast<uintptr_t>(memory.base()));
        CHECK(memory.arena().base == memory.base() + 0x02000000);
        CHECK(memory.arena().size == size_t(128) << 20);
        CHECK_FALSE(memory.arena().committed);   // reserved: the kernel commits what it uses

        // The image area is committed on request (the XBE's sections, its header page at 0x10000) and reads as zeros.
        REQUIRE(memory.commit_image(0x00010000, 0x2000));
        const uint8_t* header = xmem::host<uint8_t>(0x00010000);
        CHECK(header[0] == 0);
        std::memcpy(xmem::host<void>(0x00010000), "XBEH", 4);
        CHECK(std::memcmp(header, "XBEH", 4) == 0);
        CHECK_FALSE(memory.commit_image(0x01FFF000, 0x2000));   // past the image area, into the arena: refused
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
