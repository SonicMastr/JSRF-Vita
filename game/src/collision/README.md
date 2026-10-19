# The collision world

The global object at 0x0022FCE8 (survey §3.2, group 7): its constructor 0x00016040 allocates nine pools and sets up two 256-bucket hash tables; 0x000161B0 resets its seven entry lists. This area holds two of its methods (spec M12) and the collision tree's walk with its helpers (plan M18 T6.1).

| File | Functions |
|---|---|
| `collision.h` | `World` (the fields used, padded to the 0x10AC bytes the constructor writes), `Entry`, `Box`, `PointSet`, `TreeNode`, `Tree`, the declarations |
| `world.cpp` | `add_entry` 0x000162A0, `free_block` 0x00019760 |
| `tree.cpp` | `box_of_points` 0x00017CC0, `box_of_two_points` 0x00017A50, `box_of_three_points` 0x00017BC0, `move_point_set` 0x0001B3A0, `move_tree` 0x0001D7B0, `move_tree_at` 0x0001D940 |

- An entry list is a singly linked list with a last link (the address of the dword the next entry's address goes into). `add_entry` appends to the list headed at +0x2C (last link +0x20) and gives the entry an empty list of its own (+0x0C, +0x10) and three cleared counters. Every one of its 70 callers loads ECX with 0x0022FCE8.
- `free_block` is a method of the world (all 41 callers load ECX with 0x0022FCE8) that never reads ECX: it frees through the CRT's `free` (the thunk 0x0004A900). It binds as stdcall, and its row is lockstep-only (spec M11-D3).

- The collision tree (plan M18 T6.1): `move_tree_at` (0x0001D940) takes an object whose first dword is a tree's root and walks it with `move_tree` (0x0001D7B0). For each node and its next siblings, `move_tree` pushes the matrix stack, applies the node's translation, angles and scale, moves its point set (`move_point_set`, 0x0001B3A0), walks its children, and pops: children before the next sibling. `move_point_set` flips the set's buffer index to `(index - 1) & 1`, moves the set's points by the current matrix into the buffer it selects (`matrix::transform_point`, which copies the translation for a null input), and bounds them into the set's box with `box_of_points` (0x00017CC0). The box helpers copy the first point's bits into both corners, then grow the box by `math::min_float(corner, point)` and `math::max_float(corner, point)` per axis; that operand order decides ties of signed zeros and NaNs. 0x0001D950 builds the trees (its nodes from +0x70 of a block whose first dword is the root).
- The tree's functions are methods of the world (callers load ECX with 0x0022FCE8) that never read ECX: each passes it on, and 0x00017CC0 overwrites it before reading it. They bind as stdcall, as `free_block` does. The other box helpers have no null checks.
- One known stack difference: 0x0001D940 (`MOV EAX,[ESP+4]; MOV EDX,[EAX]; MOV [ESP+4],EDX; JMP 0x0001D7B0`) rewrites its caller's argument slot with the root before jumping, and 0x0001D7B0's `RET 4` pops it, so the original leaves the root in that dead slot; the decompiled `move_tree_at` leaves the tree's address there. The slot lies above the region `--stack-scrub` zeroes (it is the caller's), and no caller reads it after the call: the hash logs with the rows on and off are identical (`docs/superpowers/notes/2026-10-18-m18-t6-profile.md` section 11).
- 11 object methods call 0x0001D940 (heavy's and the stage's 0x000AD7C0 among them), 0x0001D950 calls 0x0001D7B0, 0x0005E880 calls 0x0001B3A0, and 12 more callers call 0x00017CC0; each of those crosses into its row once a call, where the walk's own calls are C++ calls (the M18 T6 profile, `docs/superpowers/notes/2026-10-18-m18-t6-profile.md`: 11,390 row crossings a tick in the stage before).

The rows are in `game/hybrid/src/rows/collision.cpp`; `add_entry`'s footprint and the tree's (`collision_point_set_moved`, `collision_tree_moved`, `collision_tree_at_moved`) are in `footprints_support.cpp`. The unit tests are `tests/game/test_collision_world.cpp` and `tests/game/test_collision_tree.cpp`, the footprints' `tests/game_hybrid/test_footprints_support.cpp`.

## In the game

Every-call A/B (`--ab-every 1`) of the tree's six rows, in deterministic mode from the warm snapshot, found no difference over the first 30 virtual seconds of `fast_route213.txt` (through the heavy scene: 127,972 comparisons, each row compared) and over the whole of `dogenzaka_stage.txt` (425 virtual seconds, into the stage: 1,033,194 comparisons; `box_of_points` 24,070, `box_of_two_points` 408,558, `box_of_three_points` 90,174, `move_point_set` 53,129, `move_tree` 488, `move_tree_at` 456,775). `box_of_points`, `move_point_set` and `move_tree` are also called by code that is not decompiled (their other callers), so each is compared against its original there.

`move_tree_at`'s own comparisons cover only its four-instruction stub: during its A/B, `move_tree` (0x0001D7B0) stays replaced and a nested call is never compared, so both arms run the same C++ walk. The per-frame walks under the 11 object methods are compared by an A/B of `move_tree` alone with `move_tree_at` left original (a `--replacements` file holding `-collision::move_tree_at`), so 0x0001D940's original stub jumps into `move_tree`'s A/B entry on every walk, and the original walk runs against the decompiled one: no difference over the first 30 virtual seconds of `fast_route213.txt` (13,440 comparisons) and over the whole of `dogenzaka_stage.txt` (457,261 comparisons, 25,475 frames). Inside the original walk the rows it calls (`move_point_set`, the box helpers, the matrix stack) run decompiled; they are compared on their own above.

## Not decompiled here

`add_entry`'s twins for the lists at +0x30 and +0x34 (0x000162E0, 0x00016320), the four list appends at 0x00016200-0x00016260, the constructor, the reset, the tree's builder 0x0001D950 and the world's other methods (0x00016360-0x0001D950): no batch has taken them yet.
