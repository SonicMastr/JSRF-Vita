#pragma once
// A function the linker folded (identical COMDAT folding, spec M12-D8): one body serving unrelated classes, named for
// its shape: the removal of a node from a list at +0x0C.
#include <xmem/guest.h>

#include <cstddef>
#include <cstdint>

namespace game::common {

// The shape 0x00039A40 works on: an object with a list at +0x0C (the first node, then the address of the last node's
// next field, or of the head when the list is empty), whose nodes link at +0x44 (the address of the dword pointing at
// the node) and +0x48 (the next node). Two unrelated objects have it: the zone list 0x001EFC74 (game/src/media/, its
// probes) and the object at 0x001FB820, whose 0x4C-byte nodes 0x00065E90 creates.
struct ListAt0C {
    uint8_t unknown_0x00[0x0C];
    xmem::GuestAddr head;   // +0x0C
    xmem::GuestAddr tail;   // +0x10
};
static_assert(offsetof(ListAt0C, head) == 0x0C);
static_assert(offsetof(ListAt0C, tail) == 0x10);
struct NodeLinks44 {
    uint8_t unknown_0x00[0x44];
    xmem::GuestAddr link;   // +0x44
    xmem::GuestAddr next;   // +0x48
};
static_assert(offsetof(NodeLinks44, link) == 0x44);
static_assert(offsetof(NodeLinks44, next) == 0x48);

// 0x00039A40 (thiscall: node, RET 4): unlinks `node` from the list at +0x0C and frees it (callers 0x0007E8DA with
// ECX = 0x001EFC74, 0x0007E90D with ECX = 0x001FB820). No caller reads EAX.
void remove_node_of_list_at_0c(ListAt0C* self, xmem::GuestAddr node);

}  // namespace game::common
