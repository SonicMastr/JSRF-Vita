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
| `status.cpp` | `set_status_bit` (0x00039CB0): a status bit and the task manager's game value 0x151 + bit, set to -1 through `task::set_value` (0x000127C0) |
| `lifecycle.cpp` | The reset (0x0003AED0), the spot maps' reset (0x0003B3C0), the resets and restores that keep part of the old state (0x0003B420, 0x0003B5A0, 0x0003B640, 0x0003B6A0, 0x0003B6F0, 0x0003B790), the backup (0x0003B680) and the destructor (0x0003B7C0) |

The folded getter 0x00039CA0 (`mov eax,[ecx+0xC]; ret`) lies among these methods, but one of its two callers (0x00074C70) passes another object, so it is `game::common::read_dword_at_0c` in `game/src/common/` (spec M12-D8).

What the fields mean is read from the code only:
- Kinds 0, 2 and 3 of the record tables rank lower values first and are filled with 198,000 + 3,600 * rank by a reset (55:00 to 59:00 in 1/60 s), so they read as best times; kind 1 ranks higher values first (5 - rank: scores).
- `reset` (0x0003AED0) is not the constructor proper: it does not store the vtable. The static initialiser 0x0018AD60 calls it, and so do 0x0007C160, 0x0007C290 and the three resets that keep part of the old state (0x0003B420, 0x0003B5A0, 0x0003B640).
- 0x00077400, outside the progress file, inserts the default records into the global object; the reset calls it, so it is decompiled here.

The rows are in `game/hybrid/src/rows/progress.cpp`; the unit tests are `tests/game/test_progress_*.cpp`, on the fixture `tests/game/progress_fixture.h`.

## In the game

Every-call A/B (`--ab-every 1`) of the area's rows over `new_game.txt`, `save_game.txt` and `load_game.txt` (120 virtual seconds each, spec M12 §1 criterion 4) found no difference, and the hash compare matched a pristine run with every row on. These 46 rows were never called through their own entries, and their unit tests check them. Most of the object's methods run in menus, in stages and when a save is written or loaded beyond what the scripts do.

| Row | Unit tests |
|---|---|
| `progress::back_up` | `tests/game/test_progress_lifecycle.cpp` |
| `progress::bit_2a1c` | `tests/game/test_progress_values.cpp` |
| `progress::bit_34cc` | `tests/game/test_progress_values.cpp` |
| `progress::clear_recent_spots` | `tests/game/test_progress_spots.cpp` |
| `progress::clear_status_bit` | `tests/game/test_progress_flags.cpp` |
| `progress::copy_done_to_recent_spots` | `tests/game/test_progress_spots.cpp` |
| `progress::count_bits_2a1c` | `tests/game/test_progress_values.cpp` |
| `progress::count_stage_spots` | `tests/game/test_progress_spots.cpp` |
| `progress::fill_stage_slot` | `tests/game/test_progress_values.cpp` |
| `progress::flag_matches` | `tests/game/test_progress_flags.cpp` |
| `progress::get_counter_and_seconds` | `tests/game/test_progress_values.cpp` |
| `progress::get_record` | `tests/game/test_progress_records.cpp` |
| `progress::increment_tally` | `tests/game/test_progress_values.cpp` |
| `progress::insert_default_records` | `tests/game/test_progress_records.cpp` |
| `progress::load_save` | `tests/game/test_progress_save.cpp` |
| `progress::mark_spot_done` | `tests/game/test_progress_spots.cpp` |
| `progress::open_spot` | `tests/game/test_progress_spots.cpp` |
| `progress::option_c` | `tests/game/test_progress_values.cpp` |
| `progress::reset_keeping_flag_set_3` | `tests/game/test_progress_lifecycle.cpp` |
| `progress::reset_keeping_options` | `tests/game/test_progress_lifecycle.cpp` |
| `progress::reset_keeping_records` | `tests/game/test_progress_lifecycle.cpp` |
| `progress::restore` | `tests/game/test_progress_lifecycle.cpp` |
| `progress::restore_keeping_flag_set_3` | `tests/game/test_progress_lifecycle.cpp` |
| `progress::restore_keeping_records` | `tests/game/test_progress_lifecycle.cpp` |
| `progress::set_bit_29fc` | `tests/game/test_progress_values.cpp` |
| `progress::set_bit_2a1c` | `tests/game/test_progress_values.cpp` |
| `progress::set_bit_34cc` | `tests/game/test_progress_values.cpp` |
| `progress::set_flag` | `tests/game/test_progress_flags.cpp` |
| `progress::set_option_c` | `tests/game/test_progress_values.cpp` |
| `progress::set_options_ab` | `tests/game/test_progress_values.cpp` |
| `progress::set_stage_bit` | `tests/game/test_progress_values.cpp` |
| `progress::set_stage_slot` | `tests/game/test_progress_values.cpp` |
| `progress::set_status_bit` | `tests/game/test_progress_status.cpp` |
| `progress::set_tally` | `tests/game/test_progress_values.cpp` |
| `progress::set_value_29f8` | `tests/game/test_progress_values.cpp` |
| `progress::spot_done_recently` | `tests/game/test_progress_spots.cpp` |
| `progress::spot_is_done` | `tests/game/test_progress_spots.cpp` |
| `progress::spot_is_open` | `tests/game/test_progress_spots.cpp` |
| `progress::spot_map` | `tests/game/test_progress_values.cpp` |
| `progress::spot_map_value` | `tests/game/test_progress_values.cpp` |
| `progress::spot_open_not_done` | `tests/game/test_progress_spots.cpp` |
| `progress::stage_slot` | `tests/game/test_progress_values.cpp` |
| `progress::submit_record` | `tests/game/test_progress_records.cpp` |
| `progress::tally` | `tests/game/test_progress_values.cpp` |
| `progress::write_flag` | `tests/game/test_progress_flags.cpp` |
| `progress::write_save` | `tests/game/test_progress_save.cpp` |

## Not decompiled

- The atexit destructor 0x0018C9A0 is outside the progress file.
