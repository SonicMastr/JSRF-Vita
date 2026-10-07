# The text printer and its neighbours

The game code at 0x0003BB10-0x0003E640 (spec `docs/superpowers/specs/2026-10-06-m12-progress-design.md`, S1), decompiled into portable C++. One source file of the original holds three classes, whose vtables lie next to each other (0x001CA3E8, 0x001CA440, 0x001CA4C8):

- **The text printer** (task 0x1166, vtable 0x001CA440, constructor 0x0003C150, 0x4B134 bytes). It lays out text as glyph records, 0x30 bytes each, in lists the drawing code turns into quads. It has two layers (+0x4B130 picks one), each with its own colour, scale, pen and glyph lists. Two fonts are described at 0x001F8B20:
  - font 0: Shift-JIS double-byte characters, found through the 0x56E-entry table at 0x001F7088, sorted by kind;
  - font 1: ASCII from `!` and half-width katakana, through the 0x9C-entry table at 0x001F8640, where each glyph may have its own position and width.
- **The checkpoints** (task 0x19B5, vtable 0x001CA3E8, constructor 0x0003B940): entries of 0x5C bytes, taken strictly in order. The name is ours, from that behaviour.
- **The light** (vtable 0x001CA4C8, constructor 0x0003E5F0, 0x68 bytes). It holds a direction (+0x4C), from which it builds the scene's two light vectors.
- **A drawing object with a random phase** (vtable 0x001CA490, constructor 0x0003D790, 0xA0 bytes): a class derived from the drawing object of `game/src/draw/`, whose constructor stores a fraction from the seeded generator at 0x00251F28. What it draws is not known; the name is ours.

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
| `printer_text.cpp` | Printing (round 2): `print_spots_left` (0x0003CE10, the `$g` escape), `print_text` (0x0003CF20), `print` (0x0003D170), and `print_in_game` (0x0003D5D0), its cdecl call on the game's printer |
| `checkpoints_task.cpp` | The checkpoints' task methods (round 2): `destroy_checkpoints` (0x0003BB10), `delete_checkpoints` (0x0003C040), `update_checkpoints` (0x0003BBA0), `animate_checkpoints` (0x0003BC80), and `kill_checkpoints_in_game` (0x0003BE60) |
| `light_task.cpp` | The light's task methods (round 2): `construct_light` (0x0003E5F0), `destroy_light` (0x0003E420), `delete_light` (0x0003E640) |
| `phased_draw_object.cpp` | `construct_phased_draw_object` (0x0003D790) |
| `../common/dword_setters.cpp` | Two folded setters found next to the light: `set_dword_at_44` (0x0003E430) and `set_dword_at_48` (0x0003E440) |

The cdecl functions find their object in the task table by id (`task::find_in_game`, the game's call of 0x000128C0, in `game/src/task/`): the checkpoints are task 0x19B5, the printer task 0x1166. Without the task they return 0, or -1 for the getters of a count or a key.

Printing: a text is single-byte characters and Shift-JIS pairs (lead bytes 0x80-0x9F only), with escapes after `$` (the byte table at 0x0003D114 and the jump table at 0x0003D0FC): `$$` prints a `$`, `$c<digit>` sets a colour code, `$g<2 digits>` prints that number less the progress object's count of spots done recently (0x00039FD0), `$n` starts a new line from the line start (+0x4B120), and `$x<3 digits>` sets the pen's x. Any other byte after `$`, the terminator included, is passed over, as is the terminator after a lead byte: the original then reads on past it, and so does the C++. The four functions return the original's EAX, because some of 0x0003D5D0's 53 callers return it in turn; for `print_text` that is whatever its last path left in EAX's upper 24 bits (its final `MOV AL,[EDI]` read the 0).

The checkpoints' destructor and the drawing object's constructor have MSVC exception frames, which are not decompiled (spec M12-D7): nothing in them throws. The deleting destructors and `destroy_checkpoints` free through the CRT, so their rows are lockstep-only (spec M11-D3); so is `kill_checkpoints_in_game`, which kills a whole subtree through `task::kill_list`.

Conventions: the methods are `__thiscall`. The four lookups in `printer_codes.cpp` are called as methods but never read `this`, so they are free functions that bind as `__stdcall` (the same stack and cleanup). `update_light`, the destructors, the update and animation step of the checkpoints, and the drawing object's constructor take no stack arguments and bind as `__fastcall` of their object. The rows are in `game/hybrid/src/rows/text.cpp`, their footprints in `game/hybrid/src/footprints.cpp` and (round 2) `footprints_text.cpp`. The unit tests are `tests/game/test_text_*.cpp` (round 2's task methods on `text_task_fixture.h`, a heap and a task manager) and `tests/game_hybrid/test_footprints_text.cpp`, `test_footprints_text_tasks.cpp`.

The floating point is the original's x87 code at 53 bits (spec M9-D6). Where the original stores a texture coordinate and adds the step to the stored float, the float is used; where it keeps the value on the x87 stack (`FST`, then `FADD`), the double is. `single_byte_width` and `measure` return the unrounded double their callers use.

## Paths the original takes through memory it did not write

- `layout_glyph` (0x0003D370), for a single-byte character font 1's table lacks: the original reads entry -1 of the table (0x001F8638) and takes the row and the column from stack slots it fills only when the character is found. Those slots hold the `ECX` it pushed (the printer's address) and its first argument (the text's address). The C++ uses the same two addresses, and a unit test checks it.
- `single_byte_width` (0x0003D2D0), for the same characters: it compares the character code itself with the page count, and reads entry -1. Reproduced.
- `print_text` (0x0003CF20), for `$x`: the three characters are copied into the first three bytes of a stack dword and the 0 that ends them is stored one byte later (`MOV byte ptr [ESP+0x10],0` after a `PUSH`), so `_atol` reads a fourth byte the function never writes when the three are digits (or a sign and two digits). The C++ takes that byte as 0, which is what it holds in a run with `--stack-scrub` (spec M11-D8): a run without the scrub could differ only if the stack byte there happened to be a digit.
- `add_single_byte_glyph` (0x0003CBC0), for the same characters as `layout_glyph`: the row and column are two stack dwords it never writes (`SUB ESP,8`), whatever the stack held. That cannot be reproduced, so the C++ calls `game::unreachable` there (spec M11-D4). The game reaches it only for a character other than a space that font 1's table lacks; the table has every ASCII character from `!` except `\`, `{`, `|`, `}` and `~`, and some half-width katakana.

## In the game

Every-call A/B (`--ab-every 1`) of the area's rows over `new_game.txt`, `save_game.txt` and `load_game.txt` (120 virtual seconds each, spec M12 §1 criterion 4) found no difference, and the hash compare matched a pristine run with every row on. These 25 rows were never called through their own entries, and their unit tests check them. The printer's glyph and layout functions are called from the print chain's C++ (`print_in_game` is reached), which A/B compares as a whole; the checkpoints and the light belong to stages.

| Row | Unit tests |
|---|---|
| `text::add_double_byte_glyph` | `tests/game/test_text_layout.cpp` |
| `text::add_single_byte_glyph` | `tests/game/test_text_layout.cpp` |
| `text::all_checkpoints_taken` | `tests/game/test_text_in_game.cpp` |
| `text::animate_checkpoints` | `tests/game/test_text_checkpoints_task.cpp` |
| `text::checkpoint_cursor` | `tests/game/test_text_in_game.cpp` |
| `text::checkpoint_key_a` | `tests/game/test_text_in_game.cpp` |
| `text::count_checkpoints_with_key_a` | `tests/game/test_text_in_game.cpp` |
| `text::count_checkpoints_with_key_b` | `tests/game/test_text_in_game.cpp` |
| `text::current_checkpoint_position` | `tests/game/test_text_in_game.cpp` |
| `text::destroy_light` | `tests/game/test_text_light_task.cpp` |
| `text::double_byte_kind` | `tests/game/test_text_codes.cpp` |
| `text::find_double_byte` | `tests/game/test_text_codes.cpp` |
| `text::find_kanji` | `tests/game/test_text_codes.cpp` |
| `text::find_single_byte` | `tests/game/test_text_codes.cpp` |
| `text::layout_glyph` | `tests/game/test_text_layout.cpp` |
| `text::layout_glyph_in_game` | `tests/game/test_text_in_game.cpp` |
| `text::measure` | `tests/game/test_text_measure.cpp` |
| `text::print` | `tests/game/test_text_print.cpp` |
| `text::print_spots_left` | `tests/game/test_text_print.cpp` |
| `text::set_colour` | `tests/game/test_text_codes.cpp` |
| `text::single_byte_width` | `tests/game/test_text_measure.cpp` |
| `text::take_checkpoint` | `tests/game/test_text_checkpoints.cpp` |
| `text::take_checkpoint_in_game` | `tests/game/test_text_in_game.cpp` |
| `text::update_checkpoints` | `tests/game/test_text_checkpoints_task.cpp` |
| `text::update_light` | `tests/game/test_text_light.cpp` |

## Not decompiled

The rest of the window, from `python tools/decomp_frontier.py --window 0x0003BB00-0x0003E700 --blockers`. A virtual call waits for the address-to-function registry; the other blockers are functions not decompiled yet.

| Function | What it is | Waits for |
|---|---|---|
| 0x0003BCD0 | called by the checkpoints' slot 3 | a virtual call |
| 0x0003BDD0 | called from 0x000585E0 | the checkpoints' constructor 0x0003B940 |
| 0x0003C060 | the checkpoints' vtable slot 3 (0x001CA3F4) | virtual calls, 0x0003BCD0 |
| 0x0003C150 | the printer's constructor (called at 0x0007BF96) | a virtual call, 0x00025700 |
| 0x0003C2B0 | called by the printer's slot 0 | a virtual call |
| 0x0003C310 | the printer's vtable slot 3 (0x001CA44C) | virtual calls |
| 0x0003CA00 | the printer's vtable slot 0 (0x001CA440) | 0x0003C2B0 |
| 0x0003D210 | the other caller of `print_text`: sets layer 1's settings, prints, then calls two virtual methods | virtual calls |
| 0x0003D610 | the menus' print call (about 150 call sites) | 0x0003D210 |
| 0x0003D830 | called by the slot at 0x001CA4A8 | virtual calls |
| 0x0003E210 | the drawing object's vtable slot 0 (0x001CA490; also at 0x001CA5A8) | 0x000425C0 |
| 0x0003E230 | the drawing object's vtable slot 1 (0x001CA494) | 0x00047160, virtual calls |
| 0x0003E3C0 | a vtable slot (0x001CA4A8) | 0x0003D830 |
| 0x0003E660 | the light's vtable slot 3 (0x001CA4D4) | a virtual call |
