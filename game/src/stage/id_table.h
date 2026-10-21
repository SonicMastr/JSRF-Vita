#pragma once
// The id table (vtable 0x001CC61C): a pool of 0x400 nodes of 0x18 bytes in a 256-bucket hash by the low byte of a key,
// 500 slot flags, and two small stacks of values that the ids 0x100 and 0x101 stand for. What the keys are is not known
// yet [I]; 0x0006E130 (the hottest function of the file: 3.07% of the title's game thread) turns a key into the value
// of its node. Constructed at 0x0006E000, destroyed at 0x0006E190.
#include <xmem/guest.h>

#include <cstddef>
#include <cstdint>

namespace game::stage {

using xmem::GuestAddr;

constexpr GuestAddr kIdTableVtable = 0x001CC61C;
constexpr GuestAddr kAcquireId = 0x0006E1C0;   // thiscall (a record's bytes): not decompiled yet (it needs guest::Scratch)
constexpr uint32_t kIdTableNodes = 0x400;          // the pool: 0x6000 bytes (0x0006E003: PUSH 0x6000)
constexpr uint32_t kIdTableNodeBytes = 0x18;
constexpr uint32_t kIdTableBuckets = 0x100;
constexpr uint32_t kIdTableSlots = 0x1F4;          // 0x0006E066: MOV ECX,0x1F4
constexpr uint32_t kIdTableSelectable = 10;        // the values the two selectors choose among (CMP EAX,0xA)
constexpr uint32_t kKeySelectedByA = 0x100;        // 0x0006E130: this key stands for values_a[selector_a]
constexpr uint32_t kKeySelectedByB = 0x101;        // and this one for values_b[selector_b]

// A node of the pool: where each field is is known from 0x0006E000 (the free list through +0x14), 0x0006E1C0 (a node
// taken from it: key +0, count +4, bucket links +0xC and +0x10) and 0x0006E130 (the value at +8).
struct IdNode {
    uint32_t key;                 // +0x00
    uint32_t count;               // +0x04: 1 for a new node; 0x0006E1C0 adds one for a key already present
    uint32_t value;               // +0x08: what 0x0006E130 returns
    GuestAddr bucket_previous;    // +0x0C: the link that points at this node (the bucket's head or the previous node's +0x10)
    GuestAddr bucket_next;        // +0x10: the next node of the bucket
    GuestAddr free_next;          // +0x14: the next free node while on the free list
};
static_assert(sizeof(IdNode) == kIdTableNodeBytes && offsetof(IdNode, value) == 8 && offsetof(IdNode, bucket_next) == 0x10 &&
                  offsetof(IdNode, free_next) == 0x14,
              "the pool's nodes of 0x18 bytes");

struct IdTable {
    GuestAddr vtable;                                  // +0x000: 0x001CC61C
    GuestAddr pool;                                    // +0x004: malloc(0x6000)
    GuestAddr free_first;                              // +0x008: the free list's first node (the pool)
    GuestAddr free_last;                               // +0x00C: its last (pool + 0x5FE8)
    uint32_t free_count;                               // +0x010: 0x400
    GuestAddr bucket_first[kIdTableBuckets];           // +0x014
    GuestAddr bucket_last_link[kIdTableBuckets];       // +0x414: the address of the link the next node goes into
    uint32_t slot_used[kIdTableSlots];                 // +0x814: 500 flags, zeroed by the constructor
    uint32_t selector_a;                               // +0xFE4: the index into values_a that key 0x100 stands for
    uint32_t selector_b;                               // +0xFE8
    uint32_t values_a[kIdTableSelectable];             // +0xFEC: the keys 0x100 stands for (-1 at first)
    uint32_t values_b[kIdTableSelectable];             // +0x1014
    uint32_t next_key;                                 // +0x103C: 0x10000, the counter 0x0006E360 draws new keys from
};
static_assert(offsetof(IdTable, free_count) == 0x10 && offsetof(IdTable, bucket_first) == 0x14 &&
                  offsetof(IdTable, bucket_last_link) == 0x414 && offsetof(IdTable, slot_used) == 0x814 &&
                  offsetof(IdTable, selector_a) == 0xFE4 && offsetof(IdTable, values_a) == 0xFEC &&
                  offsetof(IdTable, values_b) == 0x1014 && offsetof(IdTable, next_key) == 0x103C,
              "0x0006E000 initializes these");

// 0x0006E000 (thiscall, no arguments; fastcall of the table): allocates the pool, links its nodes into the free list,
// empties the buckets and the slots, and fills the two value stacks with -1. Returns the table (EAX).
IdTable* construct_id_table(IdTable* self);
// 0x0006E190 (thiscall, RET 4): frees the pool and, when bit 0 of `flags` is set, the table itself (the scalar deleting
// destructor). Returns the table.
IdTable* destroy_id_table(IdTable* self, uint32_t flags);
// 0x0006E0B0 / 0x0006E0D0 (thiscall, RET 8): values_a[index] / values_b[index] = value, for an index below 10.
void set_value_a(IdTable* self, uint32_t index, uint32_t value);
void set_value_b(IdTable* self, uint32_t index, uint32_t value);
// 0x0006E0F0 / 0x0006E110 (thiscall, RET 4): selector_a / selector_b = index, for an index below 10.
void select_a(IdTable* self, uint32_t index);
void select_b(IdTable* self, uint32_t index);
// 0x0006E130 (thiscall, RET 4): the value of the node whose key is `key` (or, for 0x100 and 0x101, the key the selected
// value stands for), or -1 (the whole EAX) when there is none.
uint32_t find_value(const IdTable* self, uint32_t key);

// 0x0006E7B0 (thiscall, RET 4): drops one reference of the node whose key is `key` (when there is one). At 0 the node leaves
// its bucket and goes to the free list's tail, its slot flag clears, and slot 0x3C of the render device wrapper
// (*(0x00251D6C)) is called with the node's slot. Whatever the count, the free count then goes up by one (the original
// does, even for a node that stays). A virtual call: lockstep-only.
void release_id(IdTable* self, uint32_t key);
// 0x0006E860 (thiscall, RET 4): `records` is a list of records, each a dword length and then that many bytes, ended by a
// length of 0; 0x0006E1C0 (not decompiled yet: it asks the device for a slot) is called with each record's bytes. Returns
// a new block: the count, then the dword each call returned. Lockstep-only (the device, the heap).
GuestAddr acquire_ids(IdTable* self, GuestAddr records);
// 0x0006E8D0 (thiscall, RET 4): releases each id of a block made like acquire_ids' (release_id), then frees the block.
void release_ids(IdTable* self, GuestAddr block);

}  // namespace game::stage
