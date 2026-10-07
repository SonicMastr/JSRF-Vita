// The graffiti-spot registry at 0x002314B0 (graffiti.h): building and destroying it, the query list, and finding a spot
// by its key. Every function here is a __thiscall method of the registry; none computes, they only link and copy.
#include <cstddef>
#include <cstring>

#include "crt/malloc.h"
#include "graffiti/graffiti.h"

namespace game::graffiti {
namespace {

using xmem::GuestAddr;

// The dword at guest address `address`: a list's last link points at the head or at an element's next field.
uint32_t& link_at(GuestAddr address) {
    return *xmem::host<uint32_t>(address);
}

}  // namespace

// 0x0003E690. The vtable, the serial 1, then each bucket (head 0, last link its own head) in order, then the spot list
// and the second list. The query list at +0x818 is left to clear_queries (0x0003E9A0), which 0x000123E0 calls. The
// original leaves `this` in EAX; its one caller, the static initialiser 0x0018AD80, does not read it.
void construct_registry(Registry* self) {
    self->vtable = kRegistryVtable;
    self->next_serial = 1;
    for (uint32_t i = 0; i < kBucketCount; ++i) {
        self->bucket_first[i] = 0;
        self->bucket_last_link[i] = xmem::guest(&self->bucket_first[i]);
    }
    self->spots.first = 0;
    self->spots.last_link = xmem::guest(&self->spots.first);
    self->second_list.first = 0;
    self->second_list.last_link = xmem::guest(&self->second_list.first);
}

// 0x0003EE70, the registry vtable's one slot: MSVC's scalar deleting destructor. It resets the vtable (the destructor
// itself has nothing to do), frees the object when bit 0 of `flags` is set (TEST BYTE PTR [ESP+4], 1), and returns it.
// The free goes through the CRT's free thunk 0x0004A900.
Registry* destroy_registry(Registry* self, uint32_t flags) {
    self->vtable = kRegistryVtable;
    if (flags & 1) crt::free(xmem::guest(self));
    return self;
}

// 0x0003E6F0: appends `query` to the query list. The order is the original's: the old last link gets the query, the
// list's last link becomes the query's next field, then the query's found_key, found and next are cleared. Returns the
// query, which the original leaves in EAX (its caller 0x00089C10 returns right after the call).
PositionQuery* queue_query(Registry* self, PositionQuery* query) {
    const GuestAddr address = xmem::guest(query);
    link_at(self->queries.last_link) = address;
    self->queries.last_link = address + uint32_t(offsetof(PositionQuery, next));
    query->found_key = 0;
    query->found = 0;
    query->next = 0;
    return query;
}

// 0x0003E9A0: empties the query list (the queries themselves are not touched). The original leaves the head's address
// in EAX; its one caller, 0x000123E0, loads ECX for its next call and overwrites EAX (0x00012418) before reading it.
void clear_queries(Registry* self) {
    self->queries.first = 0;
    self->queries.last_link = xmem::guest(&self->queries.first);
}

// 0x0003E720: walks the bucket of the key's low byte, comparing whole keys. nullptr (EAX 0) when the walk ends.
Spot* find_spot(Registry* self, uint32_t key) {
    for (GuestAddr s = self->bucket_first[key & 0xFF]; s != 0; s = xmem::host<Spot>(s)->next_in_bucket) {
        Spot* spot = xmem::host<Spot>(s);
        if (spot->key == key) return spot;
    }
    return nullptr;
}

// 0x0003E750.
Spot* first_spot(Registry* self) {
    return self->spots.first ? xmem::host<Spot>(self->spots.first) : nullptr;
}

// 0x0003F410: the lookup of 0x0003E720, inlined. EAX is the spot when found, else 0 (the walk ends on a null link).
Spot* set_spot_active(Registry* self, uint32_t key, uint32_t active) {
    Spot* spot = find_spot(self, key);
    if (spot) spot->active = active;
    return spot;
}

// 0x0003F450: the same lookup; 0 for a missing key.
uint32_t spot_active(Registry* self, uint32_t key) {
    const Spot* spot = find_spot(self, key);
    return spot ? spot->active : 0;
}

// 0x0003F490: the same lookup, then the three dwords of `position` copied one at a time (MOV, so their bits, NaNs
// included) into the spot's position. EAX is the spot's position (ADD EAX, 0xD4) when found, else 0.
Vector3* set_spot_position(Registry* self, uint32_t key, const Vector3* position) {
    Spot* spot = find_spot(self, key);
    if (!spot) return nullptr;
    // Dword by dword in the original's order (read x, write x, read y, ...), so an overlapping source reads as it does.
    unsigned char* to = reinterpret_cast<unsigned char*>(&spot->position);
    const unsigned char* from = reinterpret_cast<const unsigned char*>(position);
    for (int i = 0; i < 3; ++i) {
        uint32_t dword;
        std::memcpy(&dword, from + 4 * i, 4);
        std::memcpy(to + 4 * i, &dword, 4);
    }
    return &spot->position;
}

}  // namespace game::graffiti
