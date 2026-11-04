#pragma once
// The collision world (survey docs/superpowers/notes/2026-10-06-m12-frontier-survey.md §3.2, group 7): the global
// object at 0x0022FCE8. Its constructor 0x00016040 (from the static initialiser 0x0018AD00) allocates nine pools and
// sets up two 256-bucket hash tables, out to +0x10A8; 0x000161B0 resets its seven entry lists.
//
// An entry list is a singly linked list with a pointer to its last link, as the task manager's run lists are: a head
// (`first`) and `last_link`, the address of the dword the next entry's address goes into (the last entry's `next`, or
// the head itself when the list is empty). 0x000161B0 pairs them so: last links +0x00, +0x04, +0x08, +0x0C with heads
// +0x10..+0x1C, and last links +0x20, +0x24, +0x28 with heads +0x2C, +0x30, +0x34. 0x000162A0, 0x000162E0 and
// 0x00016320 are one function for each of the last three; this area has the first.
//
// Methods are free functions whose first parameter is the world (spec M12-D8); each declaration names its convention.
//
// The collision tree (tree.cpp, plan M18 T6.1): a tree of nodes, each with a translation, three angles and a scale, and
// a point set that the walk moves by the node's matrix into one of two buffers and bounds with a box. The walk and its
// helpers are methods of the world (their callers load ECX with 0x0022FCE8) that never read ECX: they pass it on to
// each other and to 0x00017CC0, which overwrites it before reading it (0x00017CD9). They bind as stdcall, as
// free_block does.
#include <xmem/guest.h>

#include <cstddef>
#include <cstdint>

#include "vector3.h"

namespace game::collision {

constexpr xmem::GuestAddr kWorld = 0x0022FCE8;

// What 0x000162A0 puts on a list: an entry with a list of its own (+0x0C, +0x10) and three counters it clears. The
// game embeds these in larger objects (callers pass `object + 0x64`, for example).
struct Entry {
    uint8_t unknown_0x00[0x0C];
    xmem::GuestAddr own_first;       // +0x0C: the head of the entry's own list, cleared
    xmem::GuestAddr own_last_link;   // +0x10: its last link, set to &own_first
    uint32_t value_0x14;             // +0x14..+0x1C: cleared
    uint32_t value_0x18;
    uint32_t value_0x1C;
    xmem::GuestPtr<Entry> next;      // +0x20: the next entry on the world's list
};
static_assert(offsetof(Entry, own_first) == 0x0C && offsetof(Entry, own_last_link) == 0x10 &&
                  offsetof(Entry, value_0x14) == 0x14 && offsetof(Entry, value_0x1C) == 0x1C &&
                  offsetof(Entry, next) == 0x20 && sizeof(Entry) == 0x24,
              "the fields 0x000162A0 writes: the last at +0x20");

// What 0x00016200, 0x00016220 and 0x00016240 put on their lists: a node whose next link is at +4 (the only field they
// write). The game embeds these in larger objects (0x000AD7C0 passes `object + 0x10C`).
struct Node {
    uint32_t unknown_0x00;
    xmem::GuestAddr next;   // +0x04
};
static_assert(offsetof(Node, next) == 4 && sizeof(Node) == 8, "the field 0x00016200 writes: +4");

// What 0x00016260 puts on its list: a record that keeps its second argument at +4, has eight dwords +0x20..+0x3C
// cleared, and links the next record at +0x40.
struct Record {
    uint32_t unknown_0x00;
    uint32_t value;                 // +0x04: the second argument
    uint8_t unknown_0x08[0x18];
    uint32_t cleared[8];            // +0x20..+0x3C
    xmem::GuestAddr next;           // +0x40
};
static_assert(offsetof(Record, value) == 4 && offsetof(Record, cleared) == 0x20 && offsetof(Record, next) == 0x40 &&
                  sizeof(Record) == 0x44,
              "the fields 0x00016260 writes");

// The world's seven lists, each a head and a last link, as 0x000161B0 pairs them (+0x00..+0x0C with the heads
// +0x10..+0x1C, +0x20..+0x28 with +0x2C..+0x34). One append function each, in this order: 0x00016200, 0x00016220,
// 0x00016240, 0x00016260, 0x000162A0, 0x000162E0, 0x00016320.
constexpr uint32_t kListCount = 7;
constexpr uint32_t kListLastLinkOffsets[kListCount] = {0x00, 0x04, 0x08, 0x0C, 0x20, 0x24, 0x28};

struct World {
    xmem::GuestAddr node_list_last_links[4];   // +0x00..+0x0C: the lists headed at +0x10..+0x1C
    uint8_t unknown_0x10[0x10];                // the four heads
    xmem::GuestAddr first_list_last_link;      // +0x20: the last link of the list headed at +0x2C (0x000162A0)
    xmem::GuestAddr second_list_last_link;     // +0x24: of the list headed at +0x30 (0x000162E0)
    xmem::GuestAddr third_list_last_link;      // +0x28: of the list headed at +0x34 (0x00016320)
    uint8_t unknown_0x2C[0x10AC - 0x2C];
};
static_assert(offsetof(World, node_list_last_links) == 0x00 && offsetof(World, first_list_last_link) == 0x20 &&
                  offsetof(World, second_list_last_link) == 0x24 && offsetof(World, third_list_last_link) == 0x28,
              "the last links 0x000161B0 pairs with the heads +0x10..+0x1C and +0x2C..+0x34");
static_assert(sizeof(World) == 0x10AC, "the extent the constructor 0x00016040 writes: its last field is +0x10A8");

// --- The collision tree (tree.cpp) ---

// An axis-aligned box: the smaller corner, then the larger (0x00017CC0 writes them at +0x00 and +0x0C).
struct Box {
    Vector3 min;
    Vector3 max;
};
static_assert(offsetof(Box, max) == 0x0C && sizeof(Box) == 24, "six floats, the smaller corner first");

// A tree node's point set. Each move flips the buffer index, writes the points moved by the current matrix into the
// buffer it selects and bounds them (0x0001B3A0).
struct PointSet {
    Box box;                                // +0x00: the box of the moved points
    uint32_t buffer_index;                  // +0x18: which buffer the last move wrote: (index - 1) & 1 at each move
    xmem::GuestPtr<Vector3> source;         // +0x1C: the points at rest
    xmem::GuestPtr<Vector3> buffers[2];     // +0x20, +0x24: the moved points, two buffers
    uint32_t count;                         // +0x28: points in the source and in each buffer
};
static_assert(offsetof(PointSet, buffer_index) == 0x18 && offsetof(PointSet, source) == 0x1C &&
                  offsetof(PointSet, buffers) == 0x20 && offsetof(PointSet, count) == 0x28,
              "the fields 0x0001B3A0 reads and writes");

// A node of the tree: its transform, applied after its parent's, its point set, and its links.
struct TreeNode {
    Vector3 translation;                    // +0x00: translate_by (0x001BAAA0)
    int32_t angles[3];                      // +0x0C: rotate_xyz (0x001BAC50): z by +0x14, then y by +0x10, x by +0x0C
    Vector3 scale;                          // +0x18: scale_by (0x001BB270)
    xmem::GuestPtr<PointSet> points;        // +0x24: may be null
    xmem::GuestPtr<TreeNode> first_child;   // +0x28
    xmem::GuestPtr<TreeNode> next_sibling;  // +0x2C
};
static_assert(offsetof(TreeNode, angles) == 0x0C && offsetof(TreeNode, scale) == 0x18 &&
                  offsetof(TreeNode, points) == 0x24 && offsetof(TreeNode, first_child) == 0x28 &&
                  offsetof(TreeNode, next_sibling) == 0x2C,
              "the fields 0x0001D7B0 reads");

// What 0x0001D940's argument points at: an object whose first dword is the tree's root (0x0001D950 builds one, with
// its nodes from +0x70; the rest of it is not read here).
struct Tree {
    xmem::GuestPtr<TreeNode> root;          // +0x00
};

// 0x00017CC0, stdcall (RET 0xC): the box of `count` points. Leaves the box alone when the box or the points are null
// or the count is 0; otherwise copies the first point into both corners, as bits, and grows the box by each other point.
void box_of_points(Box* box, const Vector3* points, uint32_t count);
// 0x00017A50, stdcall (RET 0xC): the box of two points (no null checks).
void box_of_two_points(Box* box, const Vector3* a, const Vector3* b);
// 0x00017BC0, stdcall (RET 0x10): the box of three points (no null checks).
void box_of_three_points(Box* box, const Vector3* a, const Vector3* b, const Vector3* c);
// 0x0001B3A0, a thiscall on the world bound as stdcall (RET 4): flips the set's buffer index, moves its points by the
// current matrix into the buffer it selects (0x001BAB20 each) and bounds them into its box (0x00017CC0). Nothing for a
// null set.
void move_point_set(PointSet* set);
// 0x0001D7B0, a thiscall on the world bound as stdcall (RET 4): for `node` and each of its next siblings, pushes the
// matrix stack, applies the node's translation, angles and scale, moves its point set, walks its children, and pops.
void move_tree(TreeNode* node);
// 0x0001D940, a thiscall on the world bound as stdcall (RET 4): move_tree of the tree's root. The original replaces its
// stack argument by the root and jumps to 0x0001D7B0.
void move_tree_at(const Tree* tree);

// The seven appends (thiscall; every caller loads ECX with 0x0022FCE8). Each writes the new item's address where the
// list's last link points (the last item's next link, or the head), clears the item's next link and makes the last link
// point at it. On spec M25's split worker the item goes on the worker's staged chain instead (game/src/split/split.h).
//
// 0x00016200, 0x00016220, 0x00016240 (RET 4): append `node` to the list at +0x10, +0x14 or +0x18. EAX is the address of
// its next link (ADD EAX,4).
xmem::GuestAddr add_node_to_list_0(World* self, Node* node);
xmem::GuestAddr add_node_to_list_1(World* self, Node* node);
xmem::GuestAddr add_node_to_list_2(World* self, Node* node);
// 0x00016260 (RET 8): appends `record` to the list at +0x1C, stores `value` at its +4 and clears +0x20..+0x3C. EAX is the
// address of its next link (ADD EAX,0x40).
xmem::GuestAddr add_record_to_list_3(World* self, Record* record, uint32_t value);
// 0x000162A0, thiscall (RET 4): appends `entry` to the world's list at +0x2C and gives it an empty list of its own and
// cleared counters. Returns the entry (EAX), which 19 callers return in turn.
Entry* add_entry(World* self, Entry* entry);
// 0x000162E0 and 0x00016320 (RET 4): add_entry for the lists at +0x30 and +0x34 (the last link at +0x24 or +0x28).
Entry* add_entry_to_list_5(World* self, Entry* entry);
Entry* add_entry_to_list_6(World* self, Entry* entry);
// 0x00019760, a thiscall on the world (callers load ECX with 0x0022FCE8) that never reads ECX: bound as stdcall
// (RET 4). Frees `block` (the CRT's free, through its thunk 0x0004A900).
void free_block(xmem::GuestAddr block);

}  // namespace game::collision
