# The graffiti spots

The registry of graffiti spots at 0x002314B0, the task that tracks a spot and the task that makes a group of them, decompiled into portable C++ (spec `docs/superpowers/specs/2026-10-06-m12-progress-design.md`, file S1). The functions are at 0x0003E690-0x0003FEA0: round 1 did the registry's lookups and counts, round 2 the spots' life, the queries and the tasks' destructors.

## What it is

The game's names are unknown. The names here come from what the code does, and the reading rests on this evidence:
- **Spots.** Each spot is a heap record of 0x118 bytes. Its own copy of the spot's definition from the stage's data follows it (built by 0x0003EE90). A spot has slots, and keeps a 3-bit mark per slot in a dword: slot i is at bits 3i to 3i+2, and 7 means no mark.
- **Saved marks.** The progress object 0x001EFFB0, which holds what a save holds, stores the marks dwords by stage and index (0x0003E930 and 0x0003F280 call 0x0003A3A0). 0x0003EE90 reads them back when it makes a spot (0x0003A340).
- **Mission conditions.** The condition evaluator 0x00056990 has two cases for marks: "at least N spots have every slot marked" (case 7, `count_marked_spots(1)`) and "every spot is marked" (case 8, `all_spots_marked(1)`). Its per-player cases count the spots owned by a player's +0xC9C, and add them up by the player's team (+0xCA0). 0x00054750 asks for the spots of teams 0 to 3.
- **Statistics.** 0x0004D460 fills a statistics record with `count_spots` and `count_marked_spots(0)`.

So the spots are graffiti spots, the marks are the graffiti sprayed on them, and the owners are tag battle's.

The registry finds a spot by its key through 256 hash buckets, chosen by the key's low byte. A key is a serial number times 16. The registry keeps every spot in two lists, and it also holds a list of position queries. Each list is a head plus the address of its last link, so appending a spot means writing its address through that link, the way a BSD TAILQ appends.

## Files

| File | Functions |
|---|---|
| `graffiti.h` | The structures: `Registry` (0x820 bytes), `Spot` (0x118), `SpotDefinition` (0xB8), `PositionQuery`, the spot task and its tracking entries, and the fields of the main-loop object at *(0x0022FCE0) that the task reads. Also every declaration, with its address. |
| `registry.cpp` | The constructor (0x0003E690), the scalar deleting destructor (0x0003EE70), the query list (0x0003E6F0, 0x0003E9A0), and the lookups by key (0x0003E720, 0x0003E750, 0x0003F410, 0x0003F450, 0x0003F490) |
| `counts.cpp` | The counts over the spot list (0x0003E760, 0x0003E7A0, 0x0003E830, 0x0003E870, 0x0003E8B0) |
| `definition.cpp` | Relocating a spot definition's part offsets into addresses (0x0003EE20, cdecl) |
| `spot_task.cpp` | The spot task's tracking table (0x0003EBC0, a method of the task class with vtable 0x001CA558) |
| `marks.cpp` | Saving every spot's marks in the progress object (0x0003E930) |
| `queries.cpp` | Answering the position queries (0x0003E9C0), through `media::point_in_volume` (0x0004A6F0) |
| `placement.cpp` | Placing a spot by the current matrix (0x0003EA80), and by its key (0x0003F3D0), through `draw::transform_volume` (0x0004A750) and the matrix stack |
| `spots.cpp` | Making a spot (0x0003EE90) and removing one (0x0003F280) |
| `spot_group.cpp` | The spot group (vtable 0x001CA510): its destructors (0x0003ED40, 0x0003FE00) and the value it hands its spot tasks (0x0003EDA0, and 0x0003EDF0, cdecl, by the group's task id) |
| `spot_task_lifecycle.cpp` | The spot task's destructors (0x0003F760, 0x0003FEA0) |

Each registry method is `__thiscall`:
- the ones that take stack arguments bind with `JSRF_REPLACE_THISCALL`;
- the others bind with `JSRF_REPLACE_FASTCALL` of `f(Registry*)` (spec M12-D4).

Their rows are in `game/hybrid/src/rows/graffiti.cpp` and their footprints in `game/hybrid/src/footprints_graffiti.cpp`. The rows that allocate or free (making and removing a spot, the four destructors) are lockstep-only (spec M11-D3). The unit tests are `tests/game/test_graffiti_*.cpp` (the second round's on `tests/game/graffiti_world_fixture.h`, which adds the progress object, the task manager, the matrix stack and a process heap) and `tests/game_hybrid/test_graffiti_footprints.cpp` and `test_graffiti_placement_footprints.cpp`.

## A spot's block

0x0003EE90 allocates one block for a spot, sized from its definition: 0x1D0 bytes, 0x160 per slot, and twice each part (0xA0 for points, 0x120 for planes, 0x80 for a matrix). In order, the block holds:
1. the spot (0x118 bytes);
2. its copy of the definition's header (0xB8; +0xA8 is not copied), the copy's slot definitions (0xA8 each) and the copy's parts;
3. the spot's slots (0xB8 each) and the spot's parts.

The slots and parts are the definition's moved by the current matrix (`place_spot`): bounds and points through 0x001BAB20, normals and the direction through 0x001BAC00, and the matrix part as the definition's matrix times the current one. The spot's key is the registry's serial times 16, and the marks come from the progress object's stage slots unless the stage or index is -1.

## The tasks

- **The spot task** (vtable 0x001CA558, 400 bytes from 0x0003FE20, constructor 0x0003F4E0) is a `task::Task`. It owns one spot (`spot_key`); its destructor removes the spot (saving its marks) and, when `chain_id` is not negative, clears that chain among task 0xE8's children (`task::clear_chain`).
- **The spot group** (vtable 0x001CA510, constructor 0x00040330) keeps a table of members, each a kind and a task id: kind 0 is a spot task the group made, kinds 1 and 2 are tasks 0x000BAC30 makes. `set_group_value` writes a value into each kind-0 member's `group_value` (+0x60).

The destructors' MSVC exception frames are not kept (spec M12-D7).

## Details kept exactly

Two details follow the original exactly:
- A slot's mark is read with `SHR` by `CL = 3 * slot`, which masks the shift to 5 bits. From slot 11 on, the shift therefore wraps, and the code keeps that with `& 31`.
- The spot task writes a slot's value at `this + 0xA8 + (count * 15 + slot) * 4` with no bound. A spot with more than 10 slots therefore writes past its entry, and the code does the same.

## In the game

Every-call A/B (`--ab-every 1`) of the area's rows over `new_game.txt`, `save_game.txt` and `load_game.txt` (120 virtual seconds each, spec M12 §1 criterion 4) found no difference, and the hash compare matched a pristine run with every row on. These 11 rows were never called through their own entries, and their unit tests check them. The registry's per-spot queries and the spot groups belong to a stage's spots, not the garage's.

| Row | Unit tests |
|---|---|
| `graffiti::all_spots_marked` | `tests/game/test_graffiti_counts.cpp` |
| `graffiti::count_owned_spots` | `tests/game/test_graffiti_counts.cpp` |
| `graffiti::count_team_spots` | `tests/game/test_graffiti_counts.cpp` |
| `graffiti::place_spot` | `tests/game/test_graffiti_placement.cpp` |
| `graffiti::place_spot_by_key` | `tests/game/test_graffiti_placement.cpp` |
| `graffiti::set_group_value` | `tests/game/test_graffiti_tasks.cpp` |
| `graffiti::set_group_value_by_id` | `tests/game/test_graffiti_tasks.cpp` |
| `graffiti::set_spot_active` | `tests/game/test_graffiti_registry.cpp` |
| `graffiti::set_spot_position` | `tests/game/test_graffiti_registry.cpp` |
| `graffiti::spot_active` | `tests/game/test_graffiti_registry.cpp` |
| `graffiti::track_current_object` | `tests/game/test_graffiti_spot.cpp` |

## Not decompiled

Every function of 0x0003E690-0x0003FEA0 that round 1 left is now decompiled. These functions of the same classes wait for callees that are not decompiled (`tools/decomp_frontier.py --window 0x3E690-0x40540 --blockers`):

| Address | What | Waits for |
|---|---|---|
| 0x0003F4E0 | The spot task's constructor | 0x00025700 (the media loader's get dispatcher) and 0x0006AAA0 |
| 0x0003FE20 | Allocates and constructs a spot task | 0x0003F4E0 |
| 0x0003F9E0, 0x000402C0, 0x00040300 | 0x0003F9E0, and its callers 0x000402C0 (the spot task's slot 3) and 0x00040300 | 0x00042EE0 and two virtual calls |
| 0x00040330, 0x000404C0 | The spot group's constructor, and its caller | 0x000BAC30 and 0x0003FE20 |

The atexit destructor 0x0018C9B0 lies outside S1.
