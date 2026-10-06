# The collision world

The global object at 0x0022FCE8 (survey §3.2, group 7): its constructor 0x00016040 allocates nine pools and sets up two 256-bucket hash tables; 0x000161B0 resets its seven entry lists. This area holds two of its methods (spec M12).

| File | Functions |
|---|---|
| `collision.h` | `World` (the fields used, padded to the 0x10AC bytes the constructor writes), `Entry`, the declarations |
| `world.cpp` | `add_entry` 0x000162A0, `free_block` 0x00019760 |

- An entry list is a singly linked list with a last link (the address of the dword the next entry's address goes into). `add_entry` appends to the list headed at +0x2C (last link +0x20) and gives the entry an empty list of its own (+0x0C, +0x10) and three cleared counters. Every one of its 70 callers loads ECX with 0x0022FCE8.
- `free_block` is a method of the world (all 41 callers load ECX with 0x0022FCE8) that never reads ECX: it frees through the CRT's `free` (the thunk 0x0004A900). It binds as stdcall, and its row is lockstep-only (spec M11-D3).

The rows are in `game/hybrid/src/rows/collision.cpp`, `add_entry`'s footprint in `footprints_support.cpp`; the unit tests are `tests/game/test_collision_world.cpp`.

## Not decompiled here

`add_entry`'s twins for the lists at +0x30 and +0x34 (0x000162E0, 0x00016320), the four list appends at 0x00016200-0x00016260, the constructor, the reset and the world's other methods (0x00016360-0x0001D950): no batch has taken them yet.
