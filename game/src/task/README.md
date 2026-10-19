# The task system

Most of the game's objects are tasks: instances of one root class (vtable 0x001C4390) that live in a tree owned by the task manager, the 0x8840-byte singleton at `*(0x0022FCE0)` (vtable 0x001C4458; spec M4b-D8 hashes it as `game_object`). This area holds the root class's constructor and destructor, its place in the tree, killing, the manager's run lists, task table and values, the sort list and the radix pass that sorts it, and one walk over a task's children (spec M12, survey §3.1-3.2).

| File | Functions |
|---|---|
| `task.h` | `Task` (the root class's 0x40 bytes), `TaskManager`, `RunList`, `SortNode`, `ChainedTask`, and every declaration with its address and convention |
| `task.cpp` | `construct` 0x00012100, `destroy` 0x00011000, `append_sibling` 0x00011B60, `attach` 0x00012020 |
| `kill.cpp` | `kill` 0x00011BE0, `kill_list` 0x00011C20 |
| `manager.cpp` | `set_value` 0x000127C0, `schedule` 0x000127F0, `unschedule` 0x00012840, `register_task` 0x00012870, `unregister_task` 0x00012890, `find_task` 0x000128C0, and `find_in_game`, the call most of its callers make (on the manager at `*(0x0022FCE0)`) |
| `radix_pass.cpp` | `radix_pass_descending` 0x00012A20 |
| `sort_list.cpp` | `clear_sort_list` 0x000129D0, `first_sorted` 0x000129F0, `append_sorted` 0x00012A00, `sort_descending` 0x000131A0 (plan M18 T6.5) |
| `chain.cpp` | `clear_chain` 0x000607B0 |

## The layout

- A task's tree links: parent +0x24, first child +0x28, previous and next sibling +0x2C/+0x30. Tasks without a parent are siblings in the manager's root list (`first_root`, +0x87DC). The destructor moves the parent's (or the manager's) first-child pointer on when it removes a first child; new tasks go last.
- A task's flags (+4): bit 31 killed, bit 30 never scheduled, bit 0 picks run list 0 (+0x7F9C) over run list 1 (+0x7FA4). A parent with bit 30 or bit 0 makes its new children unscheduled.
- The run lists are BSD TAILQs: the head is `first` and `last_link` (the address of the last task's `run_next`, or of `first`); a task has `run_next` (+0x34), `run_link` (+0x38: the address of the dword pointing at it) and `run_list_last` (+0x3C: the address of its list's `last_link`).
- The manager's table of tasks by id (+0x98, 0x1DF4 slots; only `register_task` checks the upper bound) and its 0x1CD values (+0x7868; `set_value` checks no bound). The task in slot 0 is the root task: a task constructed without a parent becomes its child once the root list exists.
- The sort list (+0x7FAC): `sort_first` and `sort_last_link` (the last node's `sort_next`, or `&sort_first`), then 256 bucket heads (+0x7FB4) and their last links (+0x83B4). 0x000129D0 (`clear_sort_list`) empties it, 0x00012A00 (`append_sorted`) appends a task, 0x000129F0 (`first_sorted`) reads its head. The nodes are tasks of derived classes: the key is +0x14 (the root class's `value_0x14`, which 0x000110A0 and its four siblings compute from the float at +0x10) and the link +0x40 (`SortNode`, a view of those two fields only). 0x000131A0 (`sort_descending`) runs `radix_pass_descending` at shifts 0, 8, 16 and 24: each pass is stable and joins the buckets from 255 down to 0, so the list ends sorted by key, descending. A node may lie at any address, so the pass reads and writes its fields and every link as bytes.
- `clear_chain` walks children of a derived class with a chain id at +0x170, the next id at +0x174 and a state at +0x14CC.

## Conventions and rows

The methods are thiscall, bound with `JSRF_REPLACE_THISCALL` (spec M12-D4); `destroy` has no stack argument and binds as fastcall of the task. `kill` and `kill_list` never read ECX and bind as stdcall. Return values are the originals' EAX where callers pass it on: `destroy` returns the manager's address, `set_value` its value, `clear_chain` 0 or the missing id. `kill_list` is a lockstep-only row: it kills a whole subtree, which no footprint can bound. `radix_pass_descending`'s footprint is the sort list's fields and buckets and each node's link; past seven nodes the links become runs cut at the widest gaps between them (`each_or_clusters`), because the nodes lie in more than one heap and one span across them would cross decommitted arena pages. The sort list's three functions with no stack argument (`clear_sort_list`, `first_sorted`, `sort_descending`) bind as fastcall of the manager and `append_sorted` as thiscall; none of their callers reads EAX, ECX or EDX after them, so only `first_sorted` returns a value. `clear_sort_list` writes the manager's two sort-list dwords, `append_sorted` the node's link, the dword the list's last link names and the last link (`sort_node_appended`), and `sort_descending` what the radix pass writes (`radix_pass_sorted`, the same nodes in every pass). The other rows' footprints are in `game/hybrid/src/footprints_support.cpp`; the unit tests are `tests/game/test_task_tree.cpp`, `test_task_manager.cpp` and `test_task_sort_list.cpp`, and the footprints' `tests/game_hybrid/test_footprints_support.cpp`.

`attach` reads the root task from slot 0 unchecked, as the original does; an empty slot 0 while the root list is not empty would fault there, so that path calls `game::unreachable`.

## In the game

Every-call A/B (`--ab-every 1`) of the area's rows over `new_game.txt`, `save_game.txt` and `load_game.txt` (120 virtual seconds each, spec M12 §1 criterion 4) found no difference, and the hash compare matched a pristine run with every row on. `radix_pass_descending` was compared on every call: 88,750 times over `new_game.txt`, 85,164 over `save_game.txt` and 144,334 over `load_game.txt`. The sort list's four rows (plan M18 T6.5) were compared on every call over `fast_route213.txt` (129,016 comparisons), `save_game.txt` (86,798) and `load_game.txt` (122,444), and `clear_sort_list`, `first_sorted` and `append_sorted` over `dogenzaka_stage.txt` (7,440,278); `sort_descending`'s A/B over the stage stops in the A/B harness's snapshot of its footprint (`docs/superpowers/notes/2026-10-19-m18-task-walks.md`, section 3), and the stage's hash compare with every row on, `--stack-scrub`, matches the pristine run on all 25,475 frames. These 7 rows were never called through their own entries, and their unit tests check them. The tree's helpers are called from `construct`'s and `destroy`'s C++, which A/B compares as a whole, so their own entries are never reached; `clear_chain`'s class does not run in the scripts.

| Row | Unit tests |
|---|---|
| `task::append_sibling` | `tests/game/test_task_tree.cpp` |
| `task::attach` | `tests/game/test_task_tree.cpp` |
| `task::clear_chain` | `tests/game/test_task_tree.cpp` |
| `task::register_task` | `tests/game/test_task_manager.cpp` |
| `task::schedule` | `tests/game/test_task_manager.cpp` |
| `task::unregister_task` | `tests/game/test_task_manager.cpp` |
| `task::unschedule` | `tests/game/test_task_manager.cpp` |

## Not decompiled here

- The manager's constructor (0x00012210) and destructor (0x00012390), and its other methods (0x000126D0-0x00012AC0, except 0x000129D0, 0x000129F0, 0x00012A00 and 0x00012A20): they call code that is not decompiled yet, or virtual methods (the registry).
- The walks over the tree and the run lists, which call the tasks' virtual methods: the draw walk 0x000110A0 (and its siblings 0x000112D0, 0x00011500, 0x00011730, 0x00011960), the update walk 0x00011070 and the late update walk 0x00011D00 (and their siblings), and 0x00011B90, which deletes a list of tasks and their descendants. On jsrf-native, 0x000110A0, 0x00011070 and 0x00011D00 are native hot paths (`host_native/runtime/task_walk.h`, plan M18 T6.5).
- The root class's deleting destructor (0x00011CE0) and its empty virtuals (0x00011C80, 0x00011C90).
