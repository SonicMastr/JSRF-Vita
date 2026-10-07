# The media loader

Part of S1 (0x00038000-0x00040540), decompiled into portable C++ in milestone M12 (spec `docs/superpowers/specs/2026-10-06-m12-progress-design.md`). It covers the game's data loader and, from the same source file, the zone list.

**The data loader** is subsystem 7 of the game's task manager. 0x000256A0 and its siblings fetch it with 0x000128C0(7) on the object at `*0x0022FCE0`. They then call one of five tables of 33 handlers, indexed by data type, with ECX = the loader:

| Table | Handler | Dispatcher |
|---|---|---|
| 0x001EC068 | begin(argument) | 0x00025390 |
| 0x001EC0F0 | load step | 0x00025324 |
| 0x001EC178 | is_loaded | 0x000256C0 |
| 0x001EC200 | get(a, b, c) | 0x00025700 |
| 0x001EC288 | release(argument) | 0x00025740 |

Each data type keeps its state in its own fields of the loader (`media::Loader`). This area holds the handlers of four types.

**The zone list** is the static object at 0x001EFC74 (vtable 0x001CA168). It keeps two lists:
- zones: volumes bounded by six planes, each carrying settings;
- probes: points.

Every frame the game loop (0x000123E0) gives each probe the settings of the first zone around it.

## Files

| File | Functions |
|---|---|
| `media.h` | The structures (`Loader`, `TalkEvent`, `TalkEntry`, `PartTableHeader`, `Zone`, `Probe`, `ZoneList`; a zone's six planes are a `draw::Volume`), the globals, and every declaration with its address and convention |
| `talk_event.cpp` | Type 8, talk events: `talk_table_index` 0x00038860 (cdecl), `talk_begin` 0x00038460, `talk_get` 0x00038B50, `talk_release` 0x00038B90 |
| `talk_loaded.cpp` | Type 8's is_loaded: `talk_is_loaded` 0x00038B10 (found by discovery after round 1, spec M12-D2). An id the list does not hold stops the program (`unreachable`): the original reads the null link's event |
| `title.cpp` | Type 20, the title: `title_begin` 0x00038EB0, `title_is_loaded` 0x00038ED0, `title_get` 0x00038EE0, `title_parse` 0x00038F10 (the .bin file's sections 0 and 1) |
| `logo.cpp` | Type 22, the logo: `logo_begin` 0x00039740, `logo_is_loaded` 0x00039760, `logo_get` 0x00039770 |
| `mark.cpp` | Type 24, the graffiti mark textures: `mark_begin` 0x00038DA0, `mark_is_loaded` 0x00038DC0, `mark_get` 0x00038DD0, `mark_release` 0x00038E90 |
| `zones.cpp` | The zone list: `add_zone` 0x00039920, `remove_zone` 0x000399C0, `add_probe` 0x00039A10, `update_probes` 0x00039A80, `destroy_zone_list` 0x00039B30 |
| `volume.cpp` | `point_in_volume` 0x0004A6F0 (cdecl), outside S1: the six-plane test, through `math::subtract` and the x87 `math::dot` |
| `relocate.cpp` | `relocate_parts` 0x0006EA40 (stdcall), outside S1: a part table's offsets become addresses |

Two folded functions (spec M12-D8) are in `game/src/common/` (`read_dword_at_0.cpp`, `list_at_0c.cpp`):
- `common::read_dword_at_0` (0x00043700, `MOV EAX,[ECX]; RET`). `talk_begin` reads the language at 0x001FC724 through it.
- `common::remove_node_of_list_at_0c` (0x00039A40). It removes a zone list probe, and also a node of the object at 0x001FB820, which has the same layout.

### Conventions

All loader handlers and zone-list methods are `__thiscall`. They bind as follows:
- with stack arguments, through `JSRF_REPLACE_THISCALL` (spec M12-D4);
- `add_probe` and `update_probes`, which take no stack arguments, through `JSRF_REPLACE_FASTCALL` of `f(self)`.

Every handler pops its arguments, used or not (`RET 4` or `RET 0xC`).

### Rows

The rows are in `game/hybrid/src/rows/media.cpp`:
- Rows that malloc, free or VirtualFree are lockstep-only (spec M11-D3).
- The others carry footprints:
  - `bytes_at_ecx` for the begin handlers;
  - `nothing` for the readers;
  - `probes_of_zone_list_at_ecx` for `update_probes`;
  - `part_table_at_first_argument` for `relocate_parts`.

The unit tests are `tests/game/test_media_talk.cpp`, `test_media_talk_loaded.cpp`, `test_media_types.cpp` and `test_media_zones.cpp`, on `tests/game/media_fixture.h`, which provides a process heap over the fake kernel.

## In the game

Every-call A/B (`--ab-every 1`) of the area's rows over `new_game.txt`, `save_game.txt` and `load_game.txt` (120 virtual seconds each, spec M12 §1 criterion 4) found no difference, and the hash compare matched a pristine run with every row on. These 3 rows were never called through their own entries, and their unit tests check them. The mark textures (type 24) are loaded for a stage, not in the garage or the title.

| Row | Unit tests |
|---|---|
| `media::mark_begin` | `tests/game/test_media_types.cpp` |
| `media::mark_get` | `tests/game/test_media_types.cpp` |
| `media::mark_is_loaded` | `tests/game/test_media_types.cpp` |

## Not decompiled

| Address | What | Why |
|---|---|---|
| 0x00038530 | Called by the talk load step with the language | Takes EAX as an argument (spec M12-D12) |
| 0x00038890 | Talk-event load step | Calls the file loader 0x00025DD0 and 0x00025400 (blocked), and 0x00038530 |
| 0x00038DF0 | Mark texture load step | Calls the name formatter 0x00145CCB, 0x00025DD0 and 0x00025400 |
| 0x00039070, 0x000397E0 | Title and logo .dat parsers | Call 0x0006E1C0, and 0x00039070 makes a virtual call |
| 0x00039260 | The play-demo parser | Calls 0x0006EB20 |
| 0x00039410, 0x00039850 | Title and logo load steps | Call 0x00145CCB, 0x00025DD0 and 0x00025400 |
| 0x00039620, 0x00039790 | Title and logo release | Call 0x0006E7B0, and 0x00039620 makes a virtual call |
| 0x00038090 | A handler in the table at 0x001EC2A0 (974 bytes; found by the switch-table rule of spec M12-D2) | Makes a virtual call, and calls 0x0006E7B0 |
