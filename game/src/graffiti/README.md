# The graffiti spots

The registry of graffiti spots at 0x002314B0 and one method of the task that tracks a spot, decompiled into portable C++ (spec `docs/superpowers/specs/2026-10-06-m12-progress-design.md`, file S1). The functions are at 0x0003E690-0x0003F490.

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

Each registry method is `__thiscall`:
- the ones that take stack arguments bind with `JSRF_REPLACE_THISCALL`;
- the others bind with `JSRF_REPLACE_FASTCALL` of `f(Registry*)` (spec M12-D4).

Their rows are in `game/hybrid/src/rows/graffiti.cpp` and their footprints in `game/hybrid/src/footprints_graffiti.cpp`. The unit tests are `tests/game/test_graffiti_*.cpp` and `tests/game_hybrid/test_graffiti_footprints.cpp`.

Two details follow the original exactly:
- A slot's mark is read with `SHR` by `CL = 3 * slot`, which masks the shift to 5 bits. From slot 11 on, the shift therefore wraps, and the code keeps that with `& 31`.
- The spot task writes a slot's value at `this + 0xA8 + (count * 15 + slot) * 4` with no bound. A spot with more than 10 slots therefore writes past its entry, and the code does the same.

## Not decompiled

These functions in the range wait for callees outside S1 that are not decompiled yet. Each waiting function is followed by what it is waiting for:
- **0x0003E9C0** (the query pass) waits for 0x0004A6F0, which tests a point against six planes.
- **0x0003EA80** (placing a spot) waits for 0x0004A750, which transforms six planes by the current matrix.
- **0x0003F3D0** (placing a spot found by its key) waits for 0x0003EA80.
- **0x0003ED40** (the spot task's destructor) waits for 0x00011000, the root task class's destructor. Its MSVC exception frame does not block it (spec M12-D7).
- **0x0003EDA0** (setting a value on the objects in a table) waits for 0x000128C0, the main loop's object lookup.
- **0x0003EDF0** waits for 0x000128C0 and 0x0003EDA0.

The frontier tool puts these in layers 2 and 3, because their callees are in layer 1 of the whole game.

Three functions call the progress object and come in the second round:
- 0x0003E930 saves every spot's marks;
- 0x0003EE90 makes a spot;
- 0x0003F280 removes a spot.

The atexit destructor 0x0018C9B0 lies outside S1.
