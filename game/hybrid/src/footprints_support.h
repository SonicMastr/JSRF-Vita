#pragma once
// A/B footprints (spec M9-D7, M12-D6) of the task system's and the collision world's rows: the memory outside the game
// globals that a call writes, worked out from its registers, its stack and the guest memory before the original runs
// (the same reads the original makes, none of its writes). The shapes the templates in footprints.h cover use them.
#include "game/hybrid/replacements.h"

namespace game::footprints {

// --- The task system (game/src/task/) ---

// 0x00011000 (ECX: the task): the task, its next and previous siblings, its parent (it moves the parent's
// first_child), and the manager (first_root, task_count).
void task_destroyed(const FootprintCall& call, Footprint& out);
// 0x00011B60 (ECX: the task; stack: first, parent): the task and the last sibling of `first`'s list.
void sibling_appended(const FootprintCall& call, Footprint& out);
// 0x00012020 (ECX: the task; stack: parent): the task, its new parent (the given one, or the root task in slot 0),
// that parent's last child, the manager, and the dword its run list's last_link points at.
void task_attached(const FootprintCall& call, Footprint& out);
// 0x00012100 (ECX: the task; stack: parent, id, flags): as task_attached, the run list picked by the new flags.
void task_constructed(const FootprintCall& call, Footprint& out);
// 0x00011BE0 (stack: the task): nothing for a killed task; otherwise the task, the manager (its table slot and maybe a
// run list's last_link), and the dword its run_link names and its run_next task when it is on a run list.
void task_killed(const FootprintCall& call, Footprint& out);
// 0x000127F0 (ECX: the manager; stack: the task): the manager, the task, and the dword the run list's last_link
// points at.
void task_scheduled(const FootprintCall& call, Footprint& out);
// 0x00012840 (stack: the task): when it is on a run list, the dword its run_link names, and its run_next task or the
// list's last_link.
void task_unscheduled(const FootprintCall& call, Footprint& out);
// 0x000607B0 (ECX: the parent; stack: the id): each chained child's chain_state, found as the original finds them.
// A chain longer than Footprint::kMaxRegions overflows the footprint, which stops an A/B run (never a wrong compare).
void chain_cleared(const FootprintCall& call, Footprint& out);
// 0x00012A20 (ECX: the manager; stack: the shift): the sort list's head and buckets (+0x7FAC-+0x87B3, one region), and
// the sort_next (+0x40) of each node on the sort list: one region each while they fit in the 7 regions left, or runs
// of them cut at the widest gaps (each_or_clusters: the nodes are tasks, which lie in more than one heap). A list of
// more than 0x10000 nodes overflows the footprint.
void radix_pass_sorted(const FootprintCall& call, Footprint& out);
// 0x00012A00 (ECX: the manager; stack: the node): the node's sort_next (+0x40), the dword the sort list's last link
// names (the manager's sort_first, or the last node's sort_next), and the last link itself (+0x7FB0).
void sort_node_appended(const FootprintCall& call, Footprint& out);

// --- The collision world (game/src/collision/) ---

// 0x000162A0 (ECX: the world; stack: the entry): the world, the entry, and the dword its first list's last_link
// points at.
void collision_entry_added(const FootprintCall& call, Footprint& out);
// The other six appends (ECX: the world; stack: the item): the world, the item's bytes the append writes, and the
// dword the list's last link points at. 0x00016200/0x00016220/0x00016240: the node's next link (+4, 4 bytes);
// 0x00016260: its value and block (+0x04..+0x44, one region); 0x000162E0/0x00016320: the whole entry, as
// collision_entry_added.
void collision_node_added_0(const FootprintCall& call, Footprint& out);
void collision_node_added_1(const FootprintCall& call, Footprint& out);
void collision_node_added_2(const FootprintCall& call, Footprint& out);
void collision_record_added(const FootprintCall& call, Footprint& out);
void collision_entry_added_5(const FootprintCall& call, Footprint& out);
void collision_entry_added_6(const FootprintCall& call, Footprint& out);
// 0x0001B3A0 (stack: the point set): the set's box and buffer index (+0x00-+0x1B) and the buffer the flipped index
// selects (count x 12 bytes). Nothing for a null set.
void collision_point_set_moved(const FootprintCall& call, Footprint& out);
// 0x0001D7B0 (stack: the first node) and 0x0001D940 (stack: the tree, whose first dword is the root): the matrix stack's
// slots from the one after the current matrix to the deepest the walk pushes, the current cell, and for each node's
// point set its box and index and both its buffers (a set two nodes share is moved twice), as one region each while
// they fit and else in runs cut at the widest gaps (the sets lie in more than one heap). A tree deeper than 256 levels
// or of more than 0x10000 nodes, or one that loops, overflows the footprint, which stops an A/B run.
void collision_tree_moved(const FootprintCall& call, Footprint& out);
void collision_tree_at_moved(const FootprintCall& call, Footprint& out);

// --- Drawing (game/src/draw/) ---

// 0x00151DD0 (stack: the object, contrast, brightness, channels): the table or tables the channels argument names
// (1 red at +0x004, 2 green at +0x104, 3 blue at +0x204, 256 bytes each; 4 all three, 0x300 bytes), nothing else.
void gamma_tables_written(const FootprintCall& call, Footprint& out);
// select_keyframe_of (0x0015F4A0): the current and next record addresses (+0x10, 8 bytes) of the cursor at [owner + 0x44],
// the owner being the first stack argument.
void keyframe_cursor_of_owner(const FootprintCall& call, Footprint& out);
// 0x00150D90 (stack: self, index, selector, out): the bytes the selector writes at `out`: 4 for 1, 2, 4, 8 and 0x10,
// 0x14 for 0x20, 0x44 for 0x100, nothing for another.
void material_colour_written(const FootprintCall& call, Footprint& out);

// --- Digits (game/src/digits/) ---

// 0x001087D0 (stack: value, count, digits, fill): the `count` dwords at `digits`.
void digits_written(const FootprintCall& call, Footprint& out);

}  // namespace game::footprints
