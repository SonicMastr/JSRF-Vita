# The stage renderer

The code of one source file at 0x00066xxx-0x0006FFFF (spec M20, plan batch B4 "stage draw"): the stage's (world's) draw passes, the visibility of its blocks, the id table and a few small helpers. The dispatcher at 0x00074CB0 (outside the window) calls the passes by pass number. What a class is for is known only from its code [I]; fields are named for what the functions do with them.

| File | Functions |
|---|---|
| `stage.h` | the structures (blocks, visibility, the drawing class, the view) and the declarations |
| `passes.cpp` | the draw passes 0x0006B6A0 (pass 0), 0x0006B8F0 (pass 1), 0x0006BA80 (passes 0x11/0x12), 0x0006A7C0 (pass 8), the pending list's radix pass 0x0006A8D0 and 0x0006A770 |
| `visibility.cpp` | 0x0006A970, 0x0006AAA0, 0x0006AC10 |
| `misc.cpp` | 0x000694A0, 0x0006A960, the colour packers 0x0006AD20 and 0x0006AE30 |
| `id_table.h`, `id_table.cpp` | the id table: 0x0006E000, 0x0006E190, 0x0006E0B0, 0x0006E0D0, 0x0006E0F0, 0x0006E110, 0x0006E130 |
| `device_state.h` | the render device wrapper's cached state, as the passes set it |

## Conventions of this area

- The passes and the view's scene reach the render device wrapper at `*(0x00251D6C)` and the parts' models through their vtables, so they go through `game::guest` (spec M20-D2) and are lockstep-only rows (A/B would draw twice). Each reads the vtable again for every call and the part, material and model again after a device call, as the originals do.
- The device wrapper's slots 0x110, 0x11C, 0x124, 0x138 and 0x144 cache their last value in a game global each (`kCacheState110` ...); a pass calls the slot only when its value changes (`set_cached_state`).
- `sort_pending_pass` is the stage's twin of the task manager's `radix_pass_descending` (0x00012A20): one LSD pass over the pending list (key +8, link +0xC), descending by the key byte at the shift. A/B-checked, with the footprint `pending_sorted`.
- `acquire_slot` (0x0006EA90, `device_slots.cpp`) has no row. The wrapper's slot +0x40 it calls copies a part-filled
  buffer of its own stack into the heap, so what lands there depends on the stack bytes the original's frame leaves
  below it; a decompiled caller leaves others, and `integration_diff` diverged at frame 16 in the heap
  (`tools/bisect_replacements.py`, 2026-10-21). Its translation runs; the C++ and its tests stay for the day the
  wrapper's slot is decompiled too.
- Not reached by `new_game.txt` (so not A/B-compared by `integration_diff`; their unit tests in `tests/game/test_stage_*.cpp`
  cover them): the key-frame channels (`first_marked_set_count`, `set_channel_animation`, `channel_values`,
  `advance_channel`), the save slots (`reset_header`, `fill_group`, `index_table_value`, `set_marks`, `record_address`,
  `header_field`, `group_field`, `load_save_slot`, `first_save_marker`) and the menu cursor (`select_previous`,
  `select_next`, `step_back`, `step_forward`).
