#pragma once
// The graffiti spots (spec M12 §3, survey docs/superpowers/notes/2026-10-06-m12-frontier-survey.md §3.2 group 5): the
// registry at 0x002314B0 that holds every spot of the loaded stage, and a method of the task class that tracks one spot.
//
// What the code shows (game/src/graffiti/README.md has the evidence in full):
// - a spot is a heap record of 0x118 bytes followed by its own copy of the spot's definition from the stage's data
//   (0x0003EE90 builds it);
// - each spot has a number of slots, and keeps one 3-bit mark per slot in a dword (slot i at bits 3i to 3i+2), where 7
//   means "no mark"; the progress object (0x001EFFB0) saves and restores those dwords (0x0003E930, 0x0003EE90);
// - the mission conditions (0x00056990) count the spots whose slots are all marked, and the spots one player or one team
//   owns (the callers pass a player's +0xC9C and the team numbers 0 to 3).
// So the spots are the graffiti spots, the marks the graffiti sprayed on them, and the owners the tag battle's. The
// game's own names are unknown: every name here is for what the code does.
//
// The registry finds a spot by its key through a 256-bucket hash (the key's low byte), and keeps every spot in two
// lists. Each list is a head and the address of the last link: a new spot is linked by writing its address to that
// link, the way a BSD TAILQ appends.
#include <xmem/guest.h>

#include <cstddef>
#include <cstdint>

#include "vector3.h"

namespace game::graffiti {

constexpr xmem::GuestAddr kRegistry = 0x002314B0;         // the one registry, built by the static initialiser 0x0018AD80
constexpr xmem::GuestAddr kRegistryVtable = 0x001CA508;   // one slot: 0x0003EE70, the scalar deleting destructor
constexpr xmem::GuestAddr kMainLoopPointer = 0x0022FCE0;  // the address of the main-loop object (spec M8-D2)

constexpr uint32_t kBucketCount = 256;   // the bucket is the key's low byte (AND EAX, 0xFF in every lookup)
constexpr uint32_t kNoMark = 7;          // a slot's 3-bit mark when nothing is sprayed on it
// The counts skip spots whose index in the stage is below 3 (CMP [spot+0xBC], 3; JB, unsigned): 0x0003E760-0x0003E8B0.
constexpr uint32_t kFirstCountedIndex = 3;

// A spot, 0x118 bytes: the size 0x0003EE90 allocates before the spot's copy of its definition (LEA EAX, [EBX+0x118]).
struct Spot {
    uint8_t unknown_0x000[0x98];      // +0x000 its definition's address, its bounding planes and its slots' address
    uint32_t slot_count;              // +0x098 the slots (each one has a 3-bit mark)
    uint32_t key;                     // +0x09C the registry's key: a serial number times 16 (0x0003EE90)
    uint32_t active;                  // +0x0A0 1 when made; 0x0003F410 and 0x0003F450 set and read it
    uint32_t marks;                   // +0x0A4 3 bits per slot, kNoMark when empty; the progress object saves it
    uint8_t unknown_0x0a8[4];         // +0x0A8 a second marks dword (saved as progress kind 1)
    uint32_t marks_at_creation;       // +0x0AC +0x0A4 as the spot was made with (0x0003EE90 copies it)
    uint8_t unknown_0x0b0[0xC];       // +0x0B0 +0x0A8's copy, -1, and the stage number the progress object keys by
    uint32_t index_in_stage;          // +0x0BC the spot's index in its stage's progress (-1 for none)
    uint8_t unknown_0x0c0[4];         // +0x0C0
    uint32_t uncounted;               // +0x0C4 nonzero: no count includes the spot
    uint8_t unknown_0x0c8[0xC];       // +0x0C8
    Vector3 position;                 // +0x0D4 0x0003F490 sets it
    uint8_t unknown_0x0e0[0xC];       // +0x0E0
    uint32_t owner;                   // +0x0EC the player who owns it (a player's +0xC9C), -1 when made
    uint32_t owner_team;              // +0x0F0 the owner's team (0 to 3), -1 when made
    uint8_t unknown_0x0f4[0x10];      // +0x0F4 the addresses of its optional parts, and its bucket's back link
    xmem::GuestAddr next_in_bucket;   // +0x104 the next spot with the same low key byte
    uint8_t unknown_0x108[4];         // +0x108 the spot list's back link
    xmem::GuestAddr next_spot;        // +0x10C the next spot of Registry::spots
    uint8_t unknown_0x110[8];         // +0x110 the second list's links
};
static_assert(offsetof(Spot, slot_count) == 0x98 && offsetof(Spot, key) == 0x9C && offsetof(Spot, active) == 0xA0 &&
                  offsetof(Spot, marks) == 0xA4 && offsetof(Spot, marks_at_creation) == 0xAC &&
                  offsetof(Spot, index_in_stage) == 0xBC && offsetof(Spot, uncounted) == 0xC4 &&
                  offsetof(Spot, position) == 0xD4 && offsetof(Spot, owner) == 0xEC &&
                  offsetof(Spot, owner_team) == 0xF0 && offsetof(Spot, next_in_bucket) == 0x104 &&
                  offsetof(Spot, next_spot) == 0x10C,
              "the spot's fields (0x0003E720-0x0003F490)");
static_assert(sizeof(Spot) == 0x118, "0x0003EE90: the spot's definition starts at +0x118");

// A list of the registry: the first element and the address of the link the next append writes (the head itself when
// the list is empty).
struct List {
    xmem::GuestAddr first;       // +0
    xmem::GuestAddr last_link;   // +4
};
static_assert(sizeof(List) == 8 && offsetof(List, last_link) == 4, "{head, tail pointer}");

// A point the registry tests against the spots' bounds (0x0003E9C0, not decompiled): 0x00089C10 queues one that lives
// in a player at +0x2B4, filled from the player's position (+0xCA4) and id (+8).
struct PositionQuery {
    uint8_t unknown_0x00[0xC];    // +0x00 the position
    uint32_t found_key;           // +0x0C the key of the spot that holds the point; 0 when queued
    uint32_t found;               // +0x10 1 when a spot holds it; 0 when queued
    uint8_t unknown_0x14[4];      // +0x14 the id of the player, whose own spot is skipped
    xmem::GuestAddr next;         // +0x18 the next query
};
static_assert(offsetof(PositionQuery, found_key) == 0xC && offsetof(PositionQuery, found) == 0x10 &&
                  offsetof(PositionQuery, next) == 0x18,
              "0x0003E6F0's writes");

// The registry at 0x002314B0, 0x820 bytes: the next global, 0x00231CD0, is 0x00043C00's.
struct Registry {
    xmem::GuestAddr vtable;                    // +0x000 kRegistryVtable
    uint32_t next_serial;                      // +0x004 1 when built; a new spot's key is it times 16 (0x0003EE90)
    xmem::GuestAddr bucket_first[256];         // +0x008 the first spot of each bucket
    xmem::GuestAddr bucket_last_link[256];     // +0x408 the address of each bucket's last link (Spot::next_in_bucket)
    List spots;                                // +0x808 every spot, linked through Spot::next_spot
    List second_list;                          // +0x810 every spot again, through Spot +0x114; nothing here walks it
    List queries;                              // +0x818 the queued PositionQuery records, through their +0x18
};
static_assert(offsetof(Registry, next_serial) == 4 && offsetof(Registry, bucket_first) == 8 &&
                  offsetof(Registry, bucket_last_link) == 0x408 && offsetof(Registry, spots) == 0x808 &&
                  offsetof(Registry, second_list) == 0x810 && offsetof(Registry, queries) == 0x818,
              "the registry's fields (0x0003E690, 0x0003E6F0, 0x0003E9A0)");
static_assert(sizeof(Registry) == 0x820, "the global at 0x00231CD0 follows it");

// The part of a spot's definition 0x0003EE20 relocates: the stage's data stores its parts as offsets from the
// definition's start, and 0x0003EE20 turns each nonzero one into an address. The definition is 0xB8 bytes (0x0003EE90
// puts the copy's slot definitions at +0xB8).
struct SpotDefinition {
    uint8_t unknown_0x00[0x9C];   // +0x00 six bounding planes (points, then normals) and three dwords
    xmem::GuestAddr slots;        // +0x9C the slot definitions, 0xA8 bytes each
    uint8_t unknown_0xa0[0xC];    // +0xA0 the slot count and two dwords
    xmem::GuestAddr points;       // +0xAC optional: five points and a direction (0x50 bytes)
    xmem::GuestAddr planes;       // +0xB0 optional: six more planes (0x90 bytes)
    xmem::GuestAddr matrix;       // +0xB4 optional: a matrix (0x40 bytes)
};
static_assert(offsetof(SpotDefinition, slots) == 0x9C && offsetof(SpotDefinition, points) == 0xAC &&
                  offsetof(SpotDefinition, planes) == 0xB0 && offsetof(SpotDefinition, matrix) == 0xB4 &&
                  sizeof(SpotDefinition) == 0xB8,
              "0x0003EE20's fields; 0x0003EE90 copies 0xB8 bytes of header");

// The main-loop object at *(0x0022FCE0) (the task manager, survey §3.2 group 2), as far as 0x0003EBC0 reads it.
struct MainLoop {
    uint8_t unknown_0x0000[0x87EC];
    xmem::GuestAddr tracked_object;   // +0x87EC an object whose position is at +0x44
    uint32_t tracked_id;              // +0x87F0
    uint32_t tracked_value;           // +0x87F4
};
static_assert(offsetof(MainLoop, tracked_object) == 0x87EC && offsetof(MainLoop, tracked_id) == 0x87F0 &&
                  offsetof(MainLoop, tracked_value) == 0x87F4,
              "0x0003EBC0's reads");

// One entry of a spot task's tracking table, 0x3C bytes (IMUL ECX, ECX, 0x3C in 0x0003EBC0).
struct TrackedEntry {
    uint32_t in_use;           // +0x00 1
    uint32_t id;               // +0x04 the main loop's tracked_id when added: the table's key
    uint32_t value;            // +0x08 the main loop's tracked_value when added
    uint32_t cleared;          // +0x0C 0 when added
    float distance;            // +0x10 1000 when added; the distance from the tracked object to the spot task's object
    float slot_empty[10];      // +0x14 per slot of the spot: 1.0 when its mark is kNoMark, else 0.0
};
static_assert(sizeof(TrackedEntry) == 0x3C && offsetof(TrackedEntry, id) == 4 && offsetof(TrackedEntry, value) == 8 &&
                  offsetof(TrackedEntry, cleared) == 0xC && offsetof(TrackedEntry, distance) == 0x10 &&
                  offsetof(TrackedEntry, slot_empty) == 0x14,
              "0x0003EBC0's entry");

// The task that tracks one spot (vtable 0x001CA558, whose slot 3 is 0x000402C0, 0x0003EBC0's caller), as far as
// 0x0003EBC0 uses it.
struct SpotTask {
    uint8_t unknown_0x000[0x54];
    xmem::GuestAddr object;           // +0x054 an object whose position is at +0x90
    uint32_t spot_key;                // +0x058 its spot's key in the registry
    uint8_t unknown_0x05c[0x38];
    TrackedEntry entries[4];          // +0x094
    uint32_t entry_count;             // +0x184
};
static_assert(offsetof(SpotTask, object) == 0x54 && offsetof(SpotTask, spot_key) == 0x58 &&
                  offsetof(SpotTask, entries) == 0x94 && offsetof(SpotTask, entry_count) == 0x184,
              "0x0003EBC0's fields");

// The registry (registry.cpp). All are __thiscall methods; the ones with no stack argument bind as fastcall.
void construct_registry(Registry* self);                                    // 0x0003E690
Registry* destroy_registry(Registry* self, uint32_t flags);                 // 0x0003EE70: the scalar deleting destructor
PositionQuery* queue_query(Registry* self, PositionQuery* query);           // 0x0003E6F0
void clear_queries(Registry* self);                                         // 0x0003E9A0
Spot* find_spot(Registry* self, uint32_t key);                              // 0x0003E720: nullptr when none
Spot* first_spot(Registry* self);                                           // 0x0003E750
Spot* set_spot_active(Registry* self, uint32_t key, uint32_t active);       // 0x0003F410: the spot, or nullptr
uint32_t spot_active(Registry* self, uint32_t key);                         // 0x0003F450: 0 when there is no spot
Vector3* set_spot_position(Registry* self, uint32_t key, const Vector3* position);   // 0x0003F490: the spot's, or nullptr

// The counts (counts.cpp): over Registry::spots, of the spots with `uncounted` 0 and an index in the stage of at least
// kFirstCountedIndex. `at_creation` nonzero reads Spot::marks_at_creation instead of Spot::marks.
uint32_t count_spots(Registry* self);                                       // 0x0003E760
uint32_t count_marked_spots(Registry* self, uint32_t at_creation);          // 0x0003E7A0: every slot marked
uint32_t count_owned_spots(Registry* self, uint32_t owner, uint32_t unused);   // 0x0003E830 (RET 8, reads one)
uint32_t count_team_spots(Registry* self, uint32_t team);                   // 0x0003E870
uint32_t all_spots_marked(Registry* self, uint32_t at_creation);            // 0x0003E8B0: 1 or 0

// A spot's definition (definition.cpp), cdecl.
void relocate_definition(SpotDefinition* definition);                       // 0x0003EE20

// The spot task (spot_task.cpp), __thiscall with no stack argument.
void track_current_object(SpotTask* self);                                  // 0x0003EBC0

}  // namespace game::graffiti
