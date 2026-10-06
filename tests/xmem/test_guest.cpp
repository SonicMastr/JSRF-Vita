// Guest memory (spec M9-D2): 32-bit guest addresses translated through one base, and GuestPtr fields in Xbox-layout
// structures. The base is process-wide, so every test puts it back.
#include <doctest/doctest.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <vector>

#include "xmem/guest.h"

using xmem::GuestAddr;
using xmem::GuestPtr;

namespace {

// Sets the base for one test and restores the previous one.
struct BaseScope {
    uintptr_t saved = xmem::base();
    explicit BaseScope(uintptr_t base) { xmem::set_base(base); }
    ~BaseScope() { xmem::set_base(saved); }
};

// An Xbox-layout structure with a pointer field, as the game's structures hold them.
struct Node {
    uint32_t value;
    GuestPtr<Node> next;
};
static_assert(sizeof(Node) == 8 && offsetof(Node, next) == 4, "a GuestPtr field takes one dword, as on the Xbox");

}  // namespace

TEST_CASE("xmem: GuestPtr is one little-endian dword") {
    static_assert(sizeof(GuestPtr<Node>) == 4 && alignof(GuestPtr<Node>) == 4);
    static_assert(std::is_trivially_copyable_v<GuestPtr<Node>>);
    const GuestPtr<Node> null{};
    CHECK(null.address() == 0u);
    CHECK_FALSE(null);
    CHECK(null.get() == nullptr);
}

TEST_CASE("xmem: base 0 is the identity mapping of the hybrid host") {
    BaseScope scope(0);
    alignas(4) static uint32_t word = 0x11223344;
    const uintptr_t at = reinterpret_cast<uintptr_t>(&word);
    if (at <= 0xFFFFFFFFu) {   // a 32-bit process, or a 64-bit one whose static data is low: identity applies
        CHECK(xmem::guest(&word) == GuestAddr(at));
        CHECK(xmem::host<uint32_t>(GuestAddr(at)) == &word);
    }
}

TEST_CASE("xmem: a non-zero base translates both ways, and null stays null") {
    // A buffer standing in for guest addresses [0x10000000, 0x10000100).
    std::vector<uint8_t> memory(0x100, 0);
    const GuestAddr low = 0x10000000;
    BaseScope scope(reinterpret_cast<uintptr_t>(memory.data()) - low);

    CHECK(xmem::host<uint8_t>(low) == memory.data());
    CHECK(xmem::host<uint8_t>(low + 0x40) == memory.data() + 0x40);
    CHECK(xmem::guest(memory.data() + 0x40) == low + 0x40);

    const GuestPtr<uint8_t> p = GuestPtr<uint8_t>::from(memory.data() + 0x10);
    CHECK(p.address() == low + 0x10);
    CHECK(p.get() == memory.data() + 0x10);
    CHECK(GuestPtr<uint8_t>::from(nullptr).address() == 0u);
    CHECK(GuestPtr<uint8_t>::from(nullptr).get() == nullptr);
}

TEST_CASE("xmem: structures in guest memory link through GuestPtr") {
    std::vector<uint8_t> memory(0x100, 0);
    const GuestAddr low = 0x10000000;
    BaseScope scope(reinterpret_cast<uintptr_t>(memory.data()) - low);

    Node* a = xmem::host<Node>(low);
    Node* b = xmem::host<Node>(low + 0x20);
    a->value = 1;
    a->next = GuestPtr<Node>::from(b);
    b->value = 2;
    // The link is stored as the guest address, as the original would store it.
    CHECK(memory[4] == 0x20);
    CHECK(memory[7] == 0x10);
    CHECK(a->next->value == 2u);
    CHECK((*a->next).value == 2u);
}

TEST_CASE("xmem: on a 64-bit host only pointers within 4 GB above the base are guest addresses") {
    std::vector<uint8_t> memory(0x100, 0);
    BaseScope scope(reinterpret_cast<uintptr_t>(memory.data()) + 0x80);
    CHECK(xmem::guest_fits(memory.data() + 0x80));
    CHECK(xmem::guest_fits(memory.data() + 0xFF));
    // Below the base: on a 32-bit host that is still a guest address (modulo 2^32), on a 64-bit one it is not.
    CHECK(xmem::guest_fits(memory.data()) == (sizeof(void*) == 4));
}
