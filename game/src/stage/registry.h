#pragma once
// The position registry (vtable 0x001CC618, spec M20 plan B4): entries with a position and an id in a 256-bucket hash and
// one list, and a list of listeners that 0x0006DBE0 matches against them (by distance, direction and a mask). It looks like
// a sound-source selector, but what the entries are is known only from the code [I]. The lookups follow +0x54, the list's
// link, from the bucket's first entry (not the bucket's own chain at +0x4C): the entries found are the same.
#include <xmem/guest.h>

#include <cstddef>
#include <cstdint>

#include "vector3.h"

namespace game::stage {

using xmem::GuestAddr;

constexpr GuestAddr kPositionRegistryVtable = 0x001CC618;
constexpr uint32_t kRegistryBuckets = 0x100;
constexpr uint32_t kEntryTargets = 4;   // each entry keeps up to four values in two small lists

// An entry, 0x5C bytes (0x0006DAE0 zeroes them, then sets the fields it is given).
struct RegistryEntry {
    Vector3 position;          // +0x00 (0x0006DFC0 sets it)
    uint32_t bit;              // +0x0C: which bit of a listener's mask, and which of its max distances, apply
    uint32_t id;               // +0x10
    uint32_t active;           // +0x14: 1 at creation (0x0006DEB0 sets it)
    uint32_t owner;            // +0x18
    uint32_t flag;             // +0x1C: when set, the entry becomes the best candidate before the tests
    uint32_t group;            // +0x20: -1 for every group
    uint32_t first_values[kEntryTargets];   // +0x24: values given by listeners that have mode 0x4C set (up to four)
    uint32_t first_count;      // +0x34 (0x0006DBB0 clears it)
    uint32_t second_values[kEntryTargets];  // +0x38: values given to the best entry at the end
    uint32_t second_count;     // +0x48 (0x0006DBB0 clears it)
    GuestAddr hash_next;       // +0x4C
    GuestAddr hash_prev_link;  // +0x50
    GuestAddr next;            // +0x54
    GuestAddr prev_link;       // +0x58
};
static_assert(sizeof(RegistryEntry) == 0x5C && offsetof(RegistryEntry, id) == 0x10 && offsetof(RegistryEntry, group) == 0x20 &&
                  offsetof(RegistryEntry, first_count) == 0x34 && offsetof(RegistryEntry, second_count) == 0x48 &&
                  offsetof(RegistryEntry, hash_next) == 0x4C && offsetof(RegistryEntry, next) == 0x54,
              "0x0006DAE0 allocates 0x5C bytes");

// A listener, 0x6C bytes, on the registry's second list.
struct RegistryListener {
    Vector3 position;          // +0x00
    Vector3 direction;         // +0x0C: where it faces (the entries must be within the half angle of it)
    Vector3 line_start;        // +0x18
    Vector3 line_direction;    // +0x24
    int32_t angle;             // +0x30: the full angle in binary angles (the half is used)
    float minimum_distance;    // +0x34
    float maximum_distance[3]; // +0x38: by the entry's bit; the table is read with no bound on the bit
    float height_above;        // +0x44
    float height_below;        // +0x48
    uint32_t chooses_by_id;    // +0x4C: 0: the nearest to the line wins; else entries whose id is `chosen` get `value`
    uint32_t value;            // +0x50
    uint32_t owner;            // +0x54: entries owned by it are skipped
    uint32_t chosen;           // +0x58: the id chosen last time (updated to this time's)
    uint32_t mask;             // +0x5C: the entry bits it takes
    uint32_t group_mode;       // +0x60
    uint32_t group;            // +0x64
    GuestAddr next;            // +0x68
};
static_assert(sizeof(RegistryListener) == 0x6C && offsetof(RegistryListener, angle) == 0x30 &&
                  offsetof(RegistryListener, maximum_distance) == 0x38 && offsetof(RegistryListener, chosen) == 0x58 &&
                  offsetof(RegistryListener, mask) == 0x5C && offsetof(RegistryListener, next) == 0x68,
              "0x0006DBE0");

struct PositionRegistry {
    GuestAddr vtable;                                      // +0x000: 0x001CC618
    GuestAddr bucket_first[kRegistryBuckets];              // +0x004
    GuestAddr bucket_last_link[kRegistryBuckets];          // +0x404
    GuestAddr first_entry;                                 // +0x804
    GuestAddr entry_tail_link;                             // +0x808
    GuestAddr first_listener;                              // +0x80C
    GuestAddr listener_tail_link;                          // +0x810
    uint32_t next_id;                                      // +0x814: 1 at first
};
static_assert(offsetof(PositionRegistry, bucket_last_link) == 0x404 && offsetof(PositionRegistry, first_entry) == 0x804 &&
                  offsetof(PositionRegistry, first_listener) == 0x80C && offsetof(PositionRegistry, next_id) == 0x814,
              "0x0006DA80");

// 0x0006DA80 (thiscall, no argument): empties the lists and buckets, stores the vtable, next_id = 1. Returns the registry.
PositionRegistry* construct_position_registry(PositionRegistry* self);
// 0x0006DAE0 (thiscall, RET 0x10): a new entry (malloc, zeroed) with bit = `bit`, flag = `flag`, owner = `owner`, group =
// `group`, active = 1 and the next id, put in its bucket and on the list. Returns its id. Lockstep-only (the heap).
uint32_t add_entry(PositionRegistry* self, uint32_t bit, uint32_t flag, uint32_t owner, uint32_t group);
// 0x0006DB80 (thiscall, RET 4): the entry with that id, or 0.
GuestAddr find_entry(const PositionRegistry* self, uint32_t id);
// 0x0006DEB0 (thiscall, RET 8): the entry's `active` = value, when the id exists.
void set_entry_active(PositionRegistry* self, uint32_t id, uint32_t value);
// 0x0006DF30 (thiscall, RET 4): unlinks the entry from its bucket and the list, and frees it. Lockstep-only (the heap).
void remove_entry(PositionRegistry* self, uint32_t id);
// 0x0006DFC0 (thiscall, RET 8): the entry's position = the three dwords at `position`, when the id exists.
void set_entry_position(PositionRegistry* self, uint32_t id, const uint32_t* position);
// 0x0006DBB0 (thiscall, no argument): empties the listener list and clears every entry's two counts.
void clear_listeners(PositionRegistry* self);
// 0x0006DBE0 (thiscall, no argument): for each listener, the entry it chooses (see RegistryListener) is noted in the
// listener's `chosen` and in one of the entry's value lists.
void match_listeners(PositionRegistry* self);

}  // namespace game::stage
