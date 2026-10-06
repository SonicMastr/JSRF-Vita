# The text printer and its neighbours

The game code at 0x0003BB10-0x0003E640 (spec `docs/superpowers/specs/2026-10-06-m12-progress-design.md`, S1), decompiled into portable C++. One source file of the original holds three classes, whose vtables lie next to each other (0x001CA3E8, 0x001CA440, 0x001CA4C8):

- **The text printer** (task 0x1166, vtable 0x001CA440, constructor 0x0003C150, 0x4B134 bytes). It lays out text as glyph records, 0x30 bytes each, in lists the drawing code turns into quads. It has two layers (+0x4B130 picks one), each with its own colour, scale, pen and glyph lists. Two fonts are described at 0x001F8B20:
  - font 0: Shift-JIS double-byte characters, found through the 0x56E-entry table at 0x001F7088, sorted by kind;
  - font 1: ASCII from `!` and half-width katakana, through the 0x9C-entry table at 0x001F8640, where each glyph may have its own position and width.
- **The checkpoints** (task 0x19B5, vtable 0x001CA3E8, constructor 0x0003B940): entries of 0x5C bytes, taken strictly in order. The name is ours, from that behaviour.
- **The light** (vtable 0x001CA4C8, constructor 0x0003E5F0, 0x68 bytes). It holds a direction (+0x4C), from which it builds the scene's two light vectors.

| File | Functions |
|---|---|
| `text.h` | The structures (fonts, character tables, glyphs, the printer, the checkpoints, the light) and every declaration with its address and convention |
| `printer_memory.h` | How the printer's functions reach its per-layer fields and glyph lists: guest addresses computed as the original computes them |
| `printer_codes.cpp` | `double_byte_kind` (0x0003C730), `find_double_byte` (0x0003C790), `find_kanji` (0x0003C830), `find_single_byte` (0x0003C860) |
| `printer_colour.cpp` | `set_colour` (0x0003C8D0): the eight colour codes of `$c<digit>` |
| `printer_layout.cpp` | `add_double_byte_glyph` (0x0003CA20), `add_single_byte_glyph` (0x0003CBC0), `layout_glyph` (0x0003D370), and `layout_glyph_in_game` (0x0003D650), its cdecl call on the game's printer |
| `printer_measure.cpp` | `single_byte_width` (0x0003D2D0), `measure` (0x0003D680), and `measure_in_game` (0x0003D750) |
| `checkpoints.cpp` | `take_checkpoint` (0x0003BD80), and the cdecl functions on the game's checkpoints: `take_checkpoint_in_game` (0x0003BE90), `count_checkpoints_with_key_a` (0x0003BEC0), `count_checkpoints_with_key_b` (0x0003BF00), `current_checkpoint_position` (0x0003BF40), `checkpoint_cursor` (0x0003BF90), `all_checkpoints_taken` (0x0003BFB0), `checkpoints_left` (0x0003BFE0), `checkpoint_key_a` (0x0003C010) |
| `light.cpp` | `update_light` (0x0003E450) |
| `../common/setters_text.cpp` | Two folded setters found next to the light: `set_dword_at_44` (0x0003E430) and `set_dword_at_48` (0x0003E440) |

The cdecl functions find their object in the task table by id (`task::find_in_game`, the game's call of 0x000128C0, in `game/src/task/`): the checkpoints are task 0x19B5, the printer task 0x1166. Without the task they return 0, or -1 for the getters of a count or a key.

Conventions: the methods are `__thiscall`. The four lookups in `printer_codes.cpp` are called as methods but never read `this`, so they are free functions that bind as `__stdcall` (the same stack and cleanup). `update_light` takes no stack arguments and binds as `__fastcall` of its object. The rows are in `game/hybrid/src/rows/text.cpp`, their footprints in `game/hybrid/src/footprints.cpp`. The unit tests are `tests/game/test_text_*.cpp` and `tests/game_hybrid/test_footprints_text.cpp`.

The floating point is the original's x87 code at 53 bits (spec M9-D6). Where the original stores a texture coordinate and adds the step to the stored float, the float is used; where it keeps the value on the x87 stack (`FST`, then `FADD`), the double is. `single_byte_width` and `measure` return the unrounded double their callers use.

## Paths the original takes through memory it did not write

- `layout_glyph` (0x0003D370), for a single-byte character font 1's table lacks: the original reads entry -1 of the table (0x001F8638) and takes the row and the column from stack slots it fills only when the character is found. Those slots hold the `ECX` it pushed (the printer's address) and its first argument (the text's address). The C++ uses the same two addresses, and a unit test checks it.
- `single_byte_width` (0x0003D2D0), for the same characters: it compares the character code itself with the page count, and reads entry -1. Reproduced.
- `add_single_byte_glyph` (0x0003CBC0), for the same characters: the row and column are two stack dwords it never writes (`SUB ESP,8`), whatever the stack held. That cannot be reproduced, so the C++ calls `game::unreachable` there (spec M11-D4). The game reaches it only for a character other than a space that font 1's table lacks; the table has every ASCII character from `!` except `\`, `{`, `|`, `}` and `~`, and some half-width katakana.

## Not decompiled

These functions of the window wait for a callee outside it that is not decompiled yet (the frontier tool, `tools/decomp_frontier.py --window 0x0003BB00-0x0003E700 --layers`, lists them as closable because its layers assume every earlier layer of the whole program is done):

| Function | Waits for |
|---|---|
| 0x0003BB10, the checkpoints' destructor | 0x00011000 (the task destructor), 0x00019760 (the object at 0x0022FCE8) |
| 0x0003C040, its deleting destructor | 0x0003BB10 |
| 0x0003BBA0, the checkpoints' update | 0x000162A0 (the object at 0x0022FCE8) |
| 0x0003BC80 | 0x0005E030 |
| 0x0003BE60 | 0x00011BE0, 0x00011C20 (task methods) |
| 0x0003D790, a constructor (vtable 0x001CA490) | 0x00048100, 0x00066950 |
| 0x0003E420, the light's destructor | 0x00011000 |
| 0x0003E640, its deleting destructor | 0x0003E420 |
| 0x0003E5F0, the light's constructor | 0x00012100 (the task constructor) |

The rest of the window waits for the virtual-call registry or for callers of the above (`decomp_frontier.py --blockers`).
