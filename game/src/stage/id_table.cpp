// The id table (id_table.h): its constructor and destructor, the four setters and the key lookup.
#include "stage/id_table.h"

#include <cstring>

#include "crt/malloc.h"
#include "game/global.h"
#include "game/guest.h"

namespace game::stage {
namespace {

// Pool nodes are in the game's heap at any 4-aligned address; the table's own fields are plain.
IdNode* node_at(GuestAddr address) {
    return xmem::host<IdNode>(address);
}

}  // namespace

// 0x0006E000..0x0006E0A0.
IdTable* construct_id_table(IdTable* self) {
    self->vtable = kIdTableVtable;
    // 0x0006E003..0x0006E016: PUSH 0x6000; CALL 0x0004A8F0 (a jump thunk to the CRT's malloc, game::crt::malloc).
    const GuestAddr pool = crt::malloc(kIdTableNodes * kIdTableNodeBytes);
    self->pool = pool;
    // 0x0006E019..0x0006E02B: node k's free_next (+0x14) is the next node, k + 1 (the address 4 past the field itself).
    for (uint32_t k = 0; k < kIdTableNodes; ++k) {
        const GuestAddr field = pool + 0x14 + k * kIdTableNodeBytes;
        *xmem::host<GuestAddr>(field) = field + 4;
    }
    // 0x0006E02D..0x0006E03D: the free list runs from the first node to the last, which ends it.
    self->free_first = pool;
    self->free_last = pool + (kIdTableNodes - 1) * kIdTableNodeBytes;   // pool + 0x5FE8
    node_at(self->free_last)->free_next = 0;
    self->free_count = kIdTableNodes;
    // 0x0006E044..0x0006E05C: every bucket empty: head 0, last link the head's own address.
    for (uint32_t bucket = 0; bucket < kIdTableBuckets; ++bucket) {
        self->bucket_first[bucket] = 0;
        self->bucket_last_link[bucket] = xmem::guest(&self->bucket_first[bucket]);
    }
    std::memset(self->slot_used, 0, sizeof self->slot_used);   // 0x0006E060: REP STOSD, 0x1F4 dwords from +0x814
    self->selector_a = 0;
    self->selector_b = 0;
    for (uint32_t i = 0; i < kIdTableSelectable; ++i) {   // 0x0006E079..0x0006E091: both stacks to -1, a pair a step
        self->values_a[i] = 0xFFFFFFFFu;
        self->values_b[i] = 0xFFFFFFFFu;
    }
    self->next_key = 0x10000;
    return self;
}

// 0x0006E190..0x0006E1B9. The vtable is stored first; the pool pointer is read before the table can be freed.
IdTable* destroy_id_table(IdTable* self, uint32_t flags) {
    const GuestAddr pool = self->pool;
    self->vtable = kIdTableVtable;
    crt::free(pool);   // CALL 0x0004A900, the jump thunk to _free
    if (flags & 1) crt::free(xmem::guest(self));
    return self;
}

void set_value_a(IdTable* self, uint32_t index, uint32_t value) {
    if (index < kIdTableSelectable) self->values_a[index] = value;   // CMP EAX,0xA; JAE
}

void set_value_b(IdTable* self, uint32_t index, uint32_t value) {
    if (index < kIdTableSelectable) self->values_b[index] = value;
}

void select_a(IdTable* self, uint32_t index) {
    if (index < kIdTableSelectable) self->selector_a = index;
}

void select_b(IdTable* self, uint32_t index) {
    if (index < kIdTableSelectable) self->selector_b = index;
}

// 0x0006E130..0x0006E184.
uint32_t find_value(const IdTable* self, uint32_t key) {
    // 0x0006E134..0x0006E15C: the keys 0x100 and 0x101 stand for the selected entry of a stack, read with no bound (the
    // selectors only ever hold an index below 10, but a table built elsewhere could not).
    uint32_t wanted = key;
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(self);
    if (key == kKeySelectedByA) {
        std::memcpy(&wanted, bytes + offsetof(IdTable, values_a) + self->selector_a * 4, sizeof wanted);
    } else if (key == kKeySelectedByB) {
        std::memcpy(&wanted, bytes + offsetof(IdTable, values_b) + self->selector_b * 4, sizeof wanted);
    }
    // 0x0006E15E..0x0006E184: the bucket of the key's low byte, a chain through +0x10 until a node has the key.
    for (GuestAddr node = self->bucket_first[wanted & 0xFF]; node != 0; node = node_at(node)->bucket_next) {
        if (node_at(node)->key == wanted) return node_at(node)->value;
    }
    return 0xFFFFFFFFu;   // OR EAX,-1
}

// 0x0006E7B0..0x0006E857.
void release_id(IdTable* self, uint32_t key) {
    const uint32_t bucket = key & 0xFF;
    GuestAddr node = self->bucket_first[bucket];
    while (node != 0 && node_at(node)->key != key) node = node_at(node)->bucket_next;
    if (node == 0) return;
    IdNode* n = node_at(node);
    n->count = n->count - 1;
    if (int32_t(n->count) <= 0) {
        // Out of the bucket's chain.
        *xmem::host<GuestAddr>(n->bucket_previous) = n->bucket_next;
        if (n->bucket_next != 0) {
            node_at(n->bucket_next)->bucket_previous = n->bucket_previous;
        } else {
            self->bucket_last_link[bucket] = n->bucket_previous;
        }
        // Onto the end of the free list.
        if (self->free_last != 0) {
            node_at(self->free_last)->free_next = node;
            n->free_next = 0;
            self->free_last = node;
        } else {
            self->free_first = node;
            n->free_next = 0;
            self->free_last = self->free_first;
        }
        self->slot_used[n->value] = 0;   // the node's +8 is its slot, unbounded
        const GuestAddr wrapper = global<GuestAddr>(0x00251D6C);
        guest::call_stdcall(guest::virtual_target(wrapper, 0x3C), {wrapper, node_at(node)->value});
    }
    ++self->free_count;   // 0x0006E852: reached with or without the release above
}

// 0x0006E860..0x0006E8C3.
GuestAddr acquire_ids(IdTable* self, GuestAddr records) {
    uint32_t ids[96];   // the original's 0x190 bytes of locals
    uint32_t count = 0;
    GuestAddr cursor = records;
    uint32_t length = *xmem::host<uint32_t>(cursor);
    while (length != 0) {
        cursor += 4;
        ids[count++] = guest::thiscall(kAcquireId, xmem::guest(self), {cursor});
        cursor += length;
        length = *xmem::host<uint32_t>(cursor);
    }
    const GuestAddr block = crt::malloc(count * 4 + 4);
    *xmem::host<uint32_t>(block) = count;
    if (count != 0) std::memcpy(xmem::host<uint8_t>(block + 4), ids, size_t(count) * 4);
    return block;
}

// 0x0006E8D0..0x0006E906.
void release_ids(IdTable* self, GuestAddr block) {
    const uint32_t count = *xmem::host<uint32_t>(block);
    for (uint32_t i = 0; i < count; ++i) release_id(self, *xmem::host<uint32_t>(block + 4 + i * 4));
    crt::free(block);
}

}  // namespace game::stage
