# The progress object

The game-progress object at 0x001EFFB0, decompiled into portable C++ (spec `docs/superpowers/specs/2026-10-06-m12-progress-design.md` §3, survey `docs/superpowers/notes/2026-10-06-m12-frontier-survey.md` §4). It holds what a save file holds: event flags, spots, per-stage values and records, options, and the counters a save reports. Its methods are 0x00039B50-0x0003B7E0 in the progress file S1, and every caller passes ECX = 0x001EFFB0.

The object, from its methods' reads and writes (the struct `Progress` in `progress.h` names each field and asserts its offset):
- `+0x0000`: the vtable 0x001CA3D8, whose one slot is the scalar deleting destructor 0x0003B7C0;
- `+0x0004-0x350C`: the save block, 0xD42 dwords, which `write_save` scrambles into a save file and `load_save` reads back;
- `+0x350C-0x6A14`: a backup of the save block;
- `+0x6A14-0x7098`: state outside the save: flag set 0, tally 0, the new-record marks and the two spot maps.

Nothing shows the object's real size; it is at least 0x7098 bytes, the last byte a method writes. Fields no method of this batch touches are padding (`unknown_0x2984`).

| File | Functions |
|---|---|
| `progress.h` | The object, the record structures, the save header, the globals, and every declaration with its address and convention |
| `detail.h`, `detail.cpp` | Addressing in 32 bits from the object, bit masks, bit counts and dword copies; `stage_number`, the stage-id lookup through 0x001EFC88 |
| `flags.cpp` | Event flags: ids that pack a kind (0-3), an index (below 0x200) and a value; the four 512-bit sets; the status bits at +0x14 (0x00039B50, 0x00039BE0, 0x00039CF0, 0x00039D10, 0x00039D40-0x00039DE0, 0x0003AE20) |
| `spots.cpp` | Three 256-bit spot sets (open, done, done recently), their counts, and the spots of a stage (0x00039E10-0x0003A130, 0x0003A2B0) |
| `values.cpp` | The counter, the values at +8 and +0xC, the frame count, the stage bits and slots, the options, three bit sets, three tallies and the spot maps (0x00039C70-0x00039C90, 0x0003A2F0-0x0003A8C0, 0x0003A900, 0x0003A910, 0x0003AE00, 0x0003AEA0) |
| `records.cpp` | The five-entry record tables per stage and kind: reading an entry, submitting a record, and the default records (0x0003A690, 0x0003B7E0, 0x00077400) |
| `save.cpp` | Save files: the header of bit counts, rotations and two permutations, drawn from the game's RNG (0x0003A920, 0x0003AB60) |
| `lifecycle.cpp` | The reset (0x0003AED0), the spot maps' reset (0x0003B3C0), the resets and restores that keep part of the old state (0x0003B420, 0x0003B5A0, 0x0003B640, 0x0003B6A0, 0x0003B6F0, 0x0003B790), the backup (0x0003B680) and the destructor (0x0003B7C0) |

The folded getter 0x00039CA0 (`mov eax,[ecx+0xC]; ret`) lies among these methods, but one of its two callers (0x00074C70) passes another object, so it is `game::common::read_dword_at_0c` in `game/src/common/` (spec M12-D8).

What the fields mean is read from the code only:
- Kinds 0, 2 and 3 of the record tables rank lower values first and are filled with 198,000 + 3,600 * rank by a reset (55:00 to 59:00 in 1/60 s), so they read as best times; kind 1 ranks higher values first (5 - rank: scores).
- `reset` (0x0003AED0) is not the constructor proper: it does not store the vtable. The static initialiser 0x0018AD60 calls it, and so do 0x0007C160, 0x0007C290 and the three resets that keep part of the old state (0x0003B420, 0x0003B5A0, 0x0003B640).
- 0x00077400, outside the progress file, inserts the default records into the global object; the reset calls it, so it is decompiled here.

The rows are in `game/hybrid/src/rows/progress.cpp`; the unit tests are `tests/game/test_progress_*.cpp`, on the fixture `tests/game/progress_fixture.h`.

## Not decompiled

- **0x00039CB0** (`set_status_bit`): it sets a status bit and calls 0x000127C0 on the task manager at *(0x0022FCE0), a setter of that object (`[ecx + id*4 + 0x7868] = value`). 0x000127C0 is not decompiled and belongs to another class, so 0x00039CB0 waits for it (AGENTS: decompile bottom-up).
- The atexit destructor 0x0018C9A0 is outside the progress file.
