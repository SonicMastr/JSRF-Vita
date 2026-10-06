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

#include "draw/draw.h"
#include "task/task.h"
#include "vector3.h"

namespace game::graffiti {

constexpr xmem::GuestAddr kRegistry = 0x002314B0;         // the one registry, built by the static initialiser 0x0018AD80
constexpr xmem::GuestAddr kRegistryVtable = 0x001CA508;   // one slot: 0x0003EE70, the scalar deleting destructor
constexpr xmem::GuestAddr kMainLoopPointer = 0x0022FCE0;  // the address of the main-loop object (spec M8-D2)

constexpr uint32_t kBucketCount = 256;   // the bucket is the key's low byte (AND EAX, 0xFF in every lookup)
constexpr uint32_t kNoMark = 7;          // a slot's 3-bit mark when nothing is sprayed on it
// The counts skip spots whose index in the stage is below 3 (CMP [spot+0xBC], 3; JB, unsigned): 0x0003E760-0x0003E8B0.
constexpr uint32_t kFirstCountedIndex = 3;

// A slot of a spot's definition, 0xA8 bytes (0x0003EE90 copies 0x2A dwords per slot; 0x0003EA80 steps by 0xA8).
struct SlotDefinition {
    draw::Volume bounds;              // +0x00 the slot's six planes, in the stage's space
    Vector3 point_a;                  // +0x90 a point (0x0003EA80 moves it by the current matrix)
    Vector3 point_b;                  // +0x9C another point
};
static_assert(offsetof(SlotDefinition, point_a) == 0x90 && offsetof(SlotDefinition, point_b) == 0x9C &&
                  sizeof(SlotDefinition) == 0xA8,
              "0x0003EA80's slot definition reads");

// A slot of a spot, 0xB8 bytes (0x0003EE90 sizes them 0xB8 each, 0x0003EA80 steps by 0xB8): its definition's slot moved
// by the matrix the spot was placed with.
struct SpotSlot {
    draw::Volume bounds;              // +0x00 SlotDefinition::bounds by the placing matrix
    uint32_t value_0x90;              // +0x90 0 when made; the spot task's constructor 0x0003F4E0 sets 1.5f on a marked
                                      //       slot
    Vector3 point_a;                  // +0x94 SlotDefinition::point_a by the placing matrix
    Vector3 point_b;                  // +0xA0 SlotDefinition::point_b by the placing matrix
    uint32_t value_0xac;              // +0xAC 0 when made
    uint32_t value_0xb0;              // +0xB0 0 when made
    uint32_t value_0xb4;              // +0xB4 0 when made
};
static_assert(offsetof(SpotSlot, value_0x90) == 0x90 && offsetof(SpotSlot, point_a) == 0x94 &&
                  offsetof(SpotSlot, point_b) == 0xA0 && offsetof(SpotSlot, value_0xac) == 0xAC &&
                  offsetof(SpotSlot, value_0xb4) == 0xB4 && sizeof(SpotSlot) == 0xB8,
              "0x0003EA80's and 0x0003EE90's slot writes");

// The optional points part of a definition and of a spot, 0x50 bytes (0x0003EE90 copies 0x14 dwords): five points and
// a direction that 0x0003EA80 moves, and two dwords it leaves alone.
struct SpotPoints {
    Vector3 points[5];                // +0x00 each by the current matrix (0x001BAB20)
    Vector3 direction;                // +0x3C by the current matrix's rotation (0x001BAC00)
    uint8_t unknown_0x48[8];
};
static_assert(offsetof(SpotPoints, direction) == 0x3C && sizeof(SpotPoints) == 0x50, "0x0003EA80's points part");

// A spot, 0x118 bytes: the size 0x0003EE90 allocates before the spot's copy of its definition (LEA EAX, [EBX+0x118]).
// The same allocation then holds the copy's slot definitions, the copy's parts, the spot's slots and the spot's parts,
// in that order (0x0003EE90).
struct Spot {
    xmem::GuestAddr definition;       // +0x000 its own copy of its definition (+0x118)
    draw::Volume bounds;              // +0x004 the definition's bounds by the placing matrix (0x0003EA80)
    xmem::GuestAddr slots;            // +0x094 SpotSlot[slot_count]
    uint32_t slot_count;              // +0x098 the slots (each one has a 3-bit mark)
    uint32_t key;                     // +0x09C the registry's key: a serial number times 16 (0x0003EE90)
    uint32_t active;                  // +0x0A0 1 when made; 0x0003F410 and 0x0003F450 set and read it
    uint32_t marks;                   // +0x0A4 3 bits per slot, kNoMark when empty; the progress object saves it
    uint32_t marks_2;                 // +0x0A8 a second marks dword (saved as the progress slot's half 1)
    uint32_t marks_at_creation;       // +0x0AC +0x0A4 as the spot was made with (0x0003EE90 copies it)
    uint32_t marks_2_at_creation;     // +0x0B0 +0x0A8 as the spot was made with
    uint32_t value_0xb4;              // +0x0B4 -1 when made
    uint32_t stage;                   // +0x0B8 the stage id the progress object keeps the marks under (-1 for none)
    uint32_t index_in_stage;          // +0x0BC the spot's slot in its stage's progress (-1 for none)
    uint32_t definition_value;        // +0x0C0 the definition's +0xA4
    uint32_t uncounted;               // +0x0C4 nonzero: no count includes the spot
    float scaled_time[2];             // +0x0C8 0x0003EE90's float argument times 60.0f, stored twice
    uint32_t value_0xd0;              // +0x0D0 an argument of 0x0003EE90
    Vector3 position;                 // +0x0D4 0x0003F490 sets it
    uint32_t value_0xe0;              // +0x0E0 an argument of 0x0003EE90
    uint32_t part_answers;            // +0x0E4 0 when made; nonzero: while inactive, the planes part answers queries
    uint32_t owner_id;                // +0x0E8 an argument of 0x0003EE90; a query with this id skips the spot
    uint32_t owner;                   // +0x0EC the player who owns it (a player's +0xC9C), -1 when made
    uint32_t owner_team;              // +0x0F0 the owner's team (0 to 3), -1 when made
    xmem::GuestAddr points;           // +0x0F4 optional: a SpotPoints, when the definition has one
    xmem::GuestAddr planes;           // +0x0F8 optional: a draw::Volume
    xmem::GuestAddr matrix;           // +0x0FC optional: a matrix
    xmem::GuestAddr bucket_link;      // +0x100 the link that points at the spot in its bucket
    xmem::GuestAddr next_in_bucket;   // +0x104 the next spot with the same low key byte
    xmem::GuestAddr spots_link;       // +0x108 the link that points at the spot in Registry::spots
    xmem::GuestAddr next_spot;        // +0x10C the next spot of Registry::spots
    xmem::GuestAddr second_link;      // +0x110 the same for Registry::second_list
    xmem::GuestAddr second_next;      // +0x114
};
static_assert(offsetof(Spot, bounds) == 0x04 && offsetof(Spot, slots) == 0x94 && offsetof(Spot, slot_count) == 0x98 &&
                  offsetof(Spot, key) == 0x9C && offsetof(Spot, active) == 0xA0 && offsetof(Spot, marks) == 0xA4 &&
                  offsetof(Spot, marks_2) == 0xA8 && offsetof(Spot, marks_at_creation) == 0xAC &&
                  offsetof(Spot, marks_2_at_creation) == 0xB0 && offsetof(Spot, value_0xb4) == 0xB4 &&
                  offsetof(Spot, stage) == 0xB8 && offsetof(Spot, index_in_stage) == 0xBC &&
                  offsetof(Spot, definition_value) == 0xC0 && offsetof(Spot, uncounted) == 0xC4,
              "the spot's fields (0x0003E720-0x0003F490, 0x0003EE90)");
static_assert(offsetof(Spot, scaled_time) == 0xC8 && offsetof(Spot, value_0xd0) == 0xD0 &&
                  offsetof(Spot, position) == 0xD4 && offsetof(Spot, value_0xe0) == 0xE0 &&
                  offsetof(Spot, part_answers) == 0xE4 && offsetof(Spot, owner_id) == 0xE8 &&
                  offsetof(Spot, owner) == 0xEC && offsetof(Spot, owner_team) == 0xF0 && offsetof(Spot, points) == 0xF4 &&
                  offsetof(Spot, planes) == 0xF8 && offsetof(Spot, matrix) == 0xFC,
              "the spot's fields (0x0003E9C0, 0x0003EA80, 0x0003EE90)");
static_assert(offsetof(Spot, bucket_link) == 0x100 && offsetof(Spot, next_in_bucket) == 0x104 &&
                  offsetof(Spot, spots_link) == 0x108 && offsetof(Spot, next_spot) == 0x10C &&
                  offsetof(Spot, second_link) == 0x110 && offsetof(Spot, second_next) == 0x114,
              "the list links (0x0003EE90 appends, 0x0003F280 unlinks)");
static_assert(sizeof(Spot) == 0x118, "0x0003EE90: the spot's definition starts at +0x118");

// A list of the registry: the first element and the address of the link the next append writes (the head itself when
// the list is empty).
struct List {
    xmem::GuestAddr first;       // +0
    xmem::GuestAddr last_link;   // +4
};
static_assert(sizeof(List) == 8 && offsetof(List, last_link) == 4, "{head, tail pointer}");

// A point the registry tests against the spots' bounds (0x0003E9C0): 0x00089C10 queues one that lives in a player at
// +0x2B4, filled from the player's position (+0xCA4) and id (+8).
struct PositionQuery {
    Vector3 position;             // +0x00 the point (0x0003E9C0 passes the query itself to 0x0004A6F0 as the point)
    uint32_t found_key;           // +0x0C the key of the spot that holds the point; 0 when queued
    uint32_t found;               // +0x10 1 when a spot's planes part holds it (0x0003E9C0); 0 when queued
    uint32_t id;                  // +0x14 the id of the player, whose own spot (Spot::owner_id) is skipped
    xmem::GuestAddr next;         // +0x18 the next query
};
static_assert(offsetof(PositionQuery, found_key) == 0xC && offsetof(PositionQuery, found) == 0x10 &&
                  offsetof(PositionQuery, id) == 0x14 && offsetof(PositionQuery, next) == 0x18,
              "0x0003E6F0's writes and 0x0003E9C0's reads");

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

// A spot's definition, 0xB8 bytes of header (0x0003EE90 puts the copy's slot definitions at +0xB8). The stage's data
// stores its parts as offsets from the definition's start, and 0x0003EE20 turns each nonzero one into an address.
struct SpotDefinition {
    draw::Volume bounds;          // +0x00 six bounding planes (points, then normals)
    uint32_t value_0x90;          // +0x90 copied (0x0003EE90)
    uint32_t value_0x94;          // +0x94 copied
    uint32_t value_0x98;          // +0x98 copied
    xmem::GuestAddr slots;        // +0x9C the slot definitions (SlotDefinition)
    uint32_t slot_count;          // +0xA0
    uint32_t value_0xa4;          // +0xA4 copied, and stored in Spot::definition_value
    uint8_t unknown_0xa8[4];      // +0xA8 not copied (the spot task's constructor 0x0003F4E0 reads the original's)
    xmem::GuestAddr points;       // +0xAC optional: a SpotPoints (0x50 bytes)
    xmem::GuestAddr planes;       // +0xB0 optional: six more planes (0x90 bytes)
    xmem::GuestAddr matrix;       // +0xB4 optional: a matrix (0x40 bytes)
};
static_assert(offsetof(SpotDefinition, value_0x90) == 0x90 && offsetof(SpotDefinition, value_0x98) == 0x98 &&
                  offsetof(SpotDefinition, slots) == 0x9C && offsetof(SpotDefinition, slot_count) == 0xA0 &&
                  offsetof(SpotDefinition, value_0xa4) == 0xA4 && offsetof(SpotDefinition, points) == 0xAC &&
                  offsetof(SpotDefinition, planes) == 0xB0 && offsetof(SpotDefinition, matrix) == 0xB4 &&
                  sizeof(SpotDefinition) == 0xB8,
              "0x0003EE20's and 0x0003EE90's fields; 0x0003EE90 copies 0xB8 bytes of header");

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

// The task that tracks one spot (vtable 0x001CA558, whose slot 0 is the deleting destructor 0x0003FEA0 and slot 3 is
// 0x000402C0, 0x0003EBC0's caller). A task (game/src/task/): its constructor 0x0003F4E0 calls the root constructor
// 0x00012100 first, and 0x0003FE20 allocates 400 bytes for one.
struct SpotTask {
    task::Task task;                  // +0x000 the root class
    uint8_t unknown_0x040[0x14];
    xmem::GuestAddr object;           // +0x054 the spot's definition in the stage's data (0x0003F4E0); its +0x90 is a
                                      //        point
    uint32_t spot_key;                // +0x058 its spot's key in the registry (0x0003EE90's result)
    uint8_t unknown_0x05c[4];
    uint32_t group_value;             // +0x060 0 when made; its group sets it (0x0003EDA0)
    uint8_t unknown_0x064[0x30];
    TrackedEntry entries[4];          // +0x094
    uint32_t entry_count;             // +0x184
    uint8_t unknown_0x188[4];
    int32_t chain_id;                 // +0x18C -1 when made; when not negative, the destructor clears the chain of task
                                      //        0xE8's children from it (signed: JL)
};
static_assert(offsetof(SpotTask, object) == 0x54 && offsetof(SpotTask, spot_key) == 0x58 &&
                  offsetof(SpotTask, group_value) == 0x60 && offsetof(SpotTask, entries) == 0x94 &&
                  offsetof(SpotTask, entry_count) == 0x184 && offsetof(SpotTask, chain_id) == 0x18C,
              "0x0003EBC0's, 0x0003EDA0's and 0x0003F760's fields");
static_assert(sizeof(SpotTask) == 0x190, "0x0003FE20 allocates 400 bytes");

constexpr xmem::GuestAddr kSpotTaskVtable = 0x001CA558;   // slot 0: 0x0003FEA0
constexpr int32_t kChainOwnerTask = 0xE8;                 // the task whose children 0x0003F760 clears a chain of

// A member of a spot group: a kind and the id of the task the group made for it (0x00040330).
struct GroupMember {
    uint32_t kind;   // 0: a spot task (0x0003FE20 makes it); 1 and 2: tasks 0x000BAC30 makes
    int32_t id;      // the task's id in the task manager's table
};
static_assert(sizeof(GroupMember) == 8, "0x0003EDA0 steps by 8 (ESI*8)");

// A task that makes a group of spot tasks and others from a list (vtable 0x001CA510, whose slot 0 is the deleting
// destructor 0x0003FE00; constructor 0x00040330, which allocates the member table).
struct SpotGroup {
    task::Task task;                  // +0x00 the root class (0x00040330 calls 0x00012100 first)
    uint8_t unknown_0x40[0x10];       // +0x44, +0x48, +0x4C: the constructor's arguments
    xmem::GuestAddr members;          // +0x50 GroupMember[member_count], from malloc
    uint32_t member_count;            // +0x54
};
static_assert(offsetof(SpotGroup, members) == 0x50 && offsetof(SpotGroup, member_count) == 0x54,
              "0x0003ED40's and 0x0003EDA0's fields");

constexpr xmem::GuestAddr kSpotGroupVtable = 0x001CA510;   // slot 0: 0x0003FE00

// The scale 0x0003EE90 multiplies its float argument by: FMUL [0x001CA550], read-only data holding 0x42700000 (60.0f).
constexpr float kTimeScale = 60.0f;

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

// --- The second round (spec M12, round 2) ---

// The marks (marks.cpp), __thiscall with no stack argument: hands every spot's two marks dwords to the progress object
// (0x001EFFB0) under the spot's stage and index, skipping spots with either -1.
void save_marks(Registry* self);                                            // 0x0003E930

// The queries (queries.cpp), __thiscall with no stack argument: for each queued query, the spot that holds its point.
void answer_queries(Registry* self);                                        // 0x0003E9C0

// Placing (placement.cpp), __thiscall. place_spot moves the spot's definition's bounds, slots and parts by the current
// matrix into the spot (`self` is not read); place_spot_by_key finds the spot first and does nothing without one.
void place_spot(Registry* self, Spot* spot);                                // 0x0003EA80 (RET 4)
void place_spot_by_key(Registry* self, uint32_t key);                       // 0x0003F3D0 (RET 4)

// Making and removing spots (spots.cpp), __thiscall. make_spot allocates a spot for `definition`, links it into the
// registry and places it by the current matrix; it returns the new spot's key. remove_spot saves a spot's marks,
// unlinks it and frees it; a missing key does nothing.
uint32_t make_spot(Registry* self, const SpotDefinition* definition, uint32_t stage, uint32_t index,
                   uint32_t uncounted, float time, uint32_t value_d0, uint32_t owner_id,
                   uint32_t value_e0);                                      // 0x0003EE90 (RET 0x20)
void remove_spot(Registry* self, uint32_t key);                             // 0x0003F280 (RET 4)

// The spot group (spot_group.cpp). The destructors are __thiscall: the plain one has no stack argument (fastcall of
// the group), the deleting one takes MSVC's flags (RET 4). set_group_value is __thiscall (RET 4) and
// set_group_value_by_id cdecl.
void destroy_spot_group(SpotGroup* self);                                   // 0x0003ED40
SpotGroup* delete_spot_group(SpotGroup* self, uint32_t flags);              // 0x0003FE00
void set_group_value(SpotGroup* self, uint32_t value);                      // 0x0003EDA0
void set_group_value_by_id(int32_t id, uint32_t value);                     // 0x0003EDF0

// The spot task's destructors (spot_task_lifecycle.cpp), as the group's.
void destroy_spot_task(SpotTask* self);                                     // 0x0003F760
SpotTask* delete_spot_task(SpotTask* self, uint32_t flags);                 // 0x0003FEA0

}  // namespace game::graffiti
