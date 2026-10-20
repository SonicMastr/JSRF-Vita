#pragma once
// The task system (survey docs/superpowers/notes/2026-10-06-m12-frontier-survey.md §3.1-3.2): most game objects derive
// from one root class, the task, and live in one tree that the task manager owns and runs.
//
// - The task (root class, vtable 0x001C4390): its constructor 0x00012100 puts it in the tree under a parent and in the
//   manager's table by its id; its destructor 0x00011000 takes it out of the tree. Children form a doubly linked list
//   (first child +0x28, siblings +0x2C/+0x30); the tasks without a parent form the manager's root list (+0x87DC).
// - The task manager: the 0x8840-byte singleton at *(0x0022FCE0) (vtable 0x001C4458, constructor 0x00012210; the
//   lockstep hash's `game_object`, spec M4b-D8). It holds a table of tasks by id (+0x98, 0x1DF4 slots), a table of
//   game values (+0x7868, 0x1CD dwords), two run lists (+0x7F9C and +0x7FA4), and a sort list with 256 buckets
//   (+0x7FAC), which orders tasks by a key before the game walks them.
// - A run list is BSD's TAILQ: a head (the first task, and the address of the last task's `run_next`, or of the head's
//   own `first` when empty), and in each task the next task and the address of the dword that points at it.
//
// Methods are free functions whose first parameter is the object (spec M12-D8). The conventions are the originals':
// each declaration says which, and game/hybrid binds them.
#include <xmem/guest.h>

#include <cstddef>
#include <cstdint>

namespace game::task {

constexpr xmem::GuestAddr kManagerPointer = 0x0022FCE0;   // the task manager's address
constexpr xmem::GuestAddr kTaskVtable = 0x001C4390;       // the root class's vtable (0x00012100, 0x00011000)

// Task::flags bits.
constexpr uint32_t kFlagKilled = 0x80000000;       // set once by kill (0x00011BE0), which tests the sign (JS)
constexpr uint32_t kFlagNotScheduled = 0x40000000; // never put on a run list (0x000127F0)
constexpr uint32_t kFlagFirstRunList = 0x00000001; // run list 0 (+0x7F9C) rather than run list 1 (+0x7FA4)
// A parent with either bit makes its new children kFlagNotScheduled (0x00012020: TEST [ECX+4],0x40000001).
constexpr uint32_t kFlagsChildrenNotScheduled = kFlagNotScheduled | kFlagFirstRunList;

// The root class's fields. Every task the game makes is at least this; the classes derived from it go on after +0x40.
struct Task {
    xmem::GuestAddr vtable;              // +0x00: 0x001C4390, or a derived class's
    uint32_t flags;                      // +0x04: kFlag* bits; the rest are the creator's
    int32_t id;                          // +0x08: the task's slot in the manager's table (signed: JL tests)
    uint32_t value_0x0C;                 // +0x0C: the constructor sets 1 (no function of this area reads it)
    uint8_t unknown_0x10[4];
    uint32_t value_0x14;                 // +0x14: the constructor sets 0; the sort key of a task on the manager's sort
                                         //        list (SortNode)
    uint8_t unknown_0x18[0x0C];
    xmem::GuestPtr<Task> parent;         // +0x24: null for a root task
    xmem::GuestPtr<Task> first_child;    // +0x28
    xmem::GuestPtr<Task> previous;       // +0x2C: the previous sibling; null for the first
    xmem::GuestPtr<Task> next;           // +0x30: the next sibling; null for the last
    xmem::GuestPtr<Task> run_next;       // +0x34: the next task on its run list
    xmem::GuestAddr run_link;            // +0x38: the dword that points at this task: the previous task's run_next,
                                         //        or the list's `first`
    xmem::GuestAddr run_list_last;       // +0x3C: the address of its run list's `last_link`; 0 when on none
};
static_assert(offsetof(Task, flags) == 0x04 && offsetof(Task, id) == 0x08 && offsetof(Task, value_0x0C) == 0x0C &&
                  offsetof(Task, value_0x14) == 0x14,
              "the task's header (0x00012100)");
static_assert(offsetof(Task, parent) == 0x24 && offsetof(Task, first_child) == 0x28 &&
                  offsetof(Task, previous) == 0x2C && offsetof(Task, next) == 0x30,
              "the task tree's links (0x00011000, 0x00011B60, 0x00012020)");
static_assert(offsetof(Task, run_next) == 0x34 && offsetof(Task, run_link) == 0x38 &&
                  offsetof(Task, run_list_last) == 0x3C && sizeof(Task) == 0x40,
              "the run-list links (0x000127F0, 0x00012840): the root class's last fields");

// A run list's head (0x00012210 sets first = 0 and last_link = &first).
struct RunList {
    xmem::GuestPtr<Task> first;
    xmem::GuestAddr last_link;   // the dword the next task's address goes into: the last task's run_next, or &first
};
static_assert(sizeof(RunList) == 8, "two dwords");

constexpr uint32_t kTaskSlots = 0x1DF4;    // 0x00012870's bound; 0x00012210 clears this many dwords at +0x98
constexpr uint32_t kValueSlots = 0x1CD;    // 0x00012210 clears this many dwords at +0x7868
constexpr uint32_t kSortBuckets = 0x100;   // 0x00012A20: one bucket per value of a key byte (MOV ECX,0x100)

// A node of the manager's sort list, as 0x00012A20 sees it. The nodes are tasks: 0x000110A0 and its four siblings
// (0x000112D0, 0x00011500, 0x00011730, 0x00011960) walk a run list, store a key at +0x14 made from the float at +0x10
// (its bits with the sign bit set when it is not below the constant at 0x001C43D0, else the bits negated), append the
// task (0x00012A00), sort the list (0x000131A0: passes at shifts 0, 8, 16, 24) and walk it from 0x000129F0 through
// +0x40. The +0x40 dword lies past the root class, so the nodes are a derived class's tasks; this view names only the
// two fields the sort reads and writes, which may be at any address (the pass reads and writes them as bytes).
struct SortNode {
    uint8_t unknown_0x00[0x14];
    uint32_t sort_key;              // +0x14: Task::value_0x14
    uint8_t unknown_0x18[0x28];
    xmem::GuestAddr sort_next;      // +0x40: the next node, or 0 for the last
};
static_assert(offsetof(SortNode, sort_key) == 0x14 && offsetof(SortNode, sort_next) == 0x40,
              "the key (MOV EAX,[EDX+0x14]) and the link (LEA ESI,[EDX+0x40]) of 0x00012A20");

struct TaskManager {
    xmem::GuestAddr vtable;                      // +0x0000: 0x001C4458
    uint8_t unknown_0x0004[0x94];
    xmem::GuestPtr<Task> tasks[kTaskSlots];      // +0x0098: by id
    uint32_t values[kValueSlots];                // +0x7868: game values by index (0x000127C0)
    RunList run_lists[2];                        // +0x7F9C: run list 0 (kFlagFirstRunList), +0x7FA4: run list 1
    // The sort list (see SortNode): a singly linked list of tasks with the address of its last link, which 0x000129D0
    // empties (last link = &sort_first), 0x00012A00 appends to, 0x000129F0 reads the head of, and 0x00012A20's four
    // passes sort through the buckets.
    xmem::GuestAddr sort_first;                  // +0x7FAC: the first node, or 0
    xmem::GuestAddr sort_last_link;              // +0x7FB0: the last node's sort_next, or &sort_first when empty
    xmem::GuestAddr bucket_first[kSortBuckets];      // +0x7FB4: each bucket's first node, or 0
    xmem::GuestAddr bucket_last_link[kSortBuckets];  // +0x83B4: its last node's sort_next, or &bucket_first[b]
    uint8_t unknown_0x87B4[0x87DC - 0x87B4];
    xmem::GuestPtr<Task> first_root;             // +0x87DC: the first task without a parent
    uint8_t unknown_0x87E0[8];                   // +0x87E0 is the game tick (spec M4b-D8)
    uint32_t task_count;                         // +0x87E8: tasks constructed and not yet destroyed
    xmem::GuestAddr tracked_object;              // +0x87EC: an object whose position is at +0x44 (0x0003EBC0 reads it)
    uint32_t tracked_id;                         // +0x87F0: its id, the graffiti spot tasks' tracking key
    uint32_t tracked_value;                      // +0x87F4
    uint8_t unknown_0x87F8[0x8840 - 0x87F8];
};
static_assert(offsetof(TaskManager, tasks) == 0x98 && offsetof(TaskManager, values) == 0x7868 &&
                  offsetof(TaskManager, run_lists) == 0x7F9C,
              "the manager's tables and run lists (0x00012210)");
static_assert(offsetof(TaskManager, tracked_object) == 0x87EC && offsetof(TaskManager, tracked_id) == 0x87F0 &&
                  offsetof(TaskManager, tracked_value) == 0x87F4,
              "the tracked object the graffiti spot task reads (0x0003EBC0)");
static_assert(offsetof(TaskManager, sort_first) == 0x7FAC && offsetof(TaskManager, sort_last_link) == 0x7FB0 &&
                  offsetof(TaskManager, bucket_first) == 0x7FB4 && offsetof(TaskManager, bucket_last_link) == 0x83B4 &&
                  offsetof(TaskManager, unknown_0x87B4) == 0x87B4,
              "the sort list and its buckets (0x000129D0, 0x00012A00, 0x00012A20)");
static_assert(offsetof(TaskManager, first_root) == 0x87DC && offsetof(TaskManager, task_count) == 0x87E8,
              "the root list and the task count (0x00011000, 0x00012100)");
static_assert(sizeof(TaskManager) == 0x8840, "the manager's allocation (spec M4b-D8's game_object)");

// The children 0x000607B0 walks: tasks of a derived class (or classes) that chain to each other by id.
struct ChainedTask {
    Task task;
    uint8_t unknown_0x40[0x130];
    uint32_t chain_id;            // +0x170: what 0x000607B0 looks a child up by
    uint32_t next_chain_id;       // +0x174: the next child in the chain, or 0
    uint8_t unknown_0x178[0x14CC - 0x178];
    uint32_t chain_state;         // +0x14CC: cleared along the chain
};
static_assert(offsetof(ChainedTask, chain_id) == 0x170 && offsetof(ChainedTask, next_chain_id) == 0x174 &&
                  offsetof(ChainedTask, chain_state) == 0x14CC,
              "the fields 0x000607B0 reads and writes");

// The task manager: *(0x0022FCE0).
TaskManager& manager();

// --- The task (task.cpp) ---

// 0x00012100, thiscall (RET 0xC): the root class's constructor. Stores the vtable, registers the task under `id`,
// clears its tree links, stores `id` and `flags`, attaches it under `parent` (null: under the root task, see attach),
// sets +0x14 = 0 and +0x0C = 1, and counts it. Returns the task (EAX).
Task* construct(Task* self, Task* parent, int32_t id, uint32_t flags);
// 0x00011000, thiscall with no stack arguments (fastcall of the task): the root class's destructor. Resets the vtable,
// unlinks the task from its siblings (its parent's or the manager's first-child pointer moves on when it was first) and
// uncounts it. It leaves the task's run list and table slot alone (kill does those). Returns the manager's address, which
// the original leaves in EAX and 133 of its callers return.
xmem::GuestAddr destroy(Task* self);
// 0x00011B60, thiscall (RET 8): makes the task the last sibling after `first`'s list, with `parent` as its parent.
void append_sibling(Task* self, Task* first, Task* parent);
// 0x00012020, thiscall (RET 4): puts the task in the tree as `parent`'s last child (inheriting kFlagNotScheduled when
// the parent has kFlagsChildrenNotScheduled), or, without a parent, as the root task's (the task in slot 0) last
// child; with no root list yet, it starts the root list. Then schedules it.
void attach(Task* self, Task* parent);

// --- Killing (kill.cpp) ---

// 0x00011BE0, stdcall (RET 4; ECX is never read): marks the task killed, takes it off its run list and clears its
// table slot, once.
void kill(Task* task);
// 0x00011C20, thiscall (RET 4) whose `this` is only passed on to itself (bound as stdcall): kills `first`, its
// following siblings and all their descendants, each task before its children.
void kill_list(Task* first);

// --- The manager (manager.cpp) ---

// 0x000127C0, thiscall (RET 8): values[index] = value, with no bounds check. Returns `value` (EAX).
uint32_t set_value(TaskManager* self, int32_t index, uint32_t value);
// 0x000127F0, thiscall (RET 4): appends the task to its run list (kFlagFirstRunList picks it), or, for a
// kFlagNotScheduled task, clears its run-list links.
void schedule(TaskManager* self, Task* task);
// 0x00012840, thiscall (RET 4; `this` is not read): takes the task off its run list, if it is on one. Its own links are
// left as they were.
void unschedule(TaskManager* self, Task* task);
// Spec M19-D4: a host function schedule and unschedule call first, when set (null by default, as the original). The
// overlapped draw thread walks the run lists, so the host joins it before the update changes them: a task scheduled
// while the draw walks the list may not have the fields its draw reads yet. Set before guest threads start.
using RunListHook = void (*)();
void set_run_list_hook(RunListHook hook);
// 0x00012870, thiscall (RET 8): tasks[id] = task, for 0 <= id < 0x1DF4.
void register_task(TaskManager* self, int32_t id, Task* task);
// 0x00012890, thiscall (RET 4): tasks[id] = 0 for id >= 0, with no upper bound.
void unregister_task(TaskManager* self, int32_t id);
// 0x000128C0, thiscall (RET 4): tasks[id] for id >= 0 (no upper bound), else null.
Task* find_task(TaskManager* self, int32_t id);
// find_task on the game's manager, as 1,405 of 0x000128C0's 1,411 call sites make the call (PUSH id; MOV ECX,
// [0x0022FCE0]; CALL): the task's guest address, or 0.
xmem::GuestAddr find_in_game(int32_t id);

// --- The sort list (radix_pass.cpp) ---

// 0x00012A20, thiscall (RET 4): one pass of a least-significant-digit radix sort of the sort list. Empties the 256
// buckets, moves each node in list order to the end of the bucket of its key's byte at `shift` ((key >> (shift & 31)) &
// 0xFF: x86's SHR masks the count), clearing its sort_next, and joins the buckets from 255 down to 0 into the sort list
// again. Equal bytes keep their order, so passes at 0, 8, 16 and 24 (0x000131A0) sort the list by key, descending.
// Its callers read none of EAX, ECX or EDX after it (0x000131A0, 0x000131F0).
void radix_pass_descending(TaskManager* self, uint32_t shift);

// --- The sort list around the pass (sort_list.cpp; plan M18 T6.5) ---
// The draw walk 0x000110A0 and its four siblings call these four in this order: clear, append each task they draw,
// sort, then walk the list from its head. No caller reads EAX, ECX or EDX after one of them (each caller's next
// instruction loads what it uses), so the three without a result return nothing.

// 0x000129D0, thiscall with no stack arguments (fastcall of the manager): empties the sort list, sort_first = 0, and
// sets its last link to the sort_first of the manager at *(0x0022FCE0), which it reads again rather than use ECX.
void clear_sort_list(TaskManager* self);
// 0x000129F0, thiscall with no stack arguments (fastcall of the manager): the sort list's first node (EAX), or 0.
xmem::GuestAddr first_sorted(TaskManager* self);
// 0x00012A00, thiscall (RET 4): appends `node` to the sort list: clears its sort_next, stores its address through
// the list's last link, and makes its sort_next the last link, in that order.
void append_sorted(TaskManager* self, SortNode* node);
// 0x000131A0, thiscall with no stack arguments (fastcall of the manager): radix_pass_descending at shifts 0, 8, 16
// and 24, which sorts the list by key, descending; equal keys keep their order.
void sort_descending(TaskManager* self);

// --- Chains of children (chain.cpp) ---

// 0x000607B0, thiscall (RET 4): finds the child whose chain_id is `id`, clears its chain_state, and goes on to the
// child its next_chain_id names, until a chain ends. Returns 0, or the next_chain_id no child has (EAX).
uint32_t clear_chain(Task* self, uint32_t id);

}  // namespace game::task
