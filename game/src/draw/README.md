# Drawing objects

The code of one source file at 0x00046xxx-0x0004A7A0, which uses the matrix stack: a class with vtable 0x001CAA8C, and after it the convex volume helpers (spec M12). What the class draws is not known yet, so its fields are named for their offsets and the values the constructor gives them.

| File | Functions |
|---|---|
| `draw.h` | `DrawObject` (0x74 bytes), `Volume` (six points, then six normals), `GammaRamp`, `GammaControl`, `ColourValue`, `MaterialRecord`, `PackedMaterial`, the declarations |
| `draw_object.cpp` | `construct_draw_object` 0x00048100, `transform_volume` 0x0004A750 |
| `gamma.cpp` | `build_gamma_ramp` 0x00151DD0 (plan M18 T6.4) |
| `colour.cpp` | `pack_rgb` 0x001560C0, `pack_argb` 0x00156050, `get_material_colour` 0x00150D90 (plan M18 T6.3) |

- `construct_draw_object` is the class's constructor (thiscall with no stack argument, bound as fastcall of the object). 25 callers allocate 0x74 bytes for one; four derived classes' constructors (0x0003D790, 0x00040540, 0x000416C0, 0x00069A30) call it first. It stores two thunks at +0x64 and +0x68 that call vtable slots 0x40 and 0x58 of the object at +0x04.
- `transform_volume` (cdecl) moves a volume by the current matrix: each point through 0x001BAB20 and each normal through 0x001BAC00 (`game/src/matrix/`).

- Since plan M18 T6.3 and T6.4 the area also holds three functions of the renderer's source file at 0x0014xxxx-0x0015xxxx, which the M18 T6 profile ranked (`docs/superpowers/notes/2026-10-18-m18-t6-profile.md`):
  - `build_gamma_ramp` (0x00151DD0, slot 5 of the vtable at 0x001E1270, run from the main loop three times a tick in every window) builds a 256-byte ramp from a contrast and a brightness, each in [-1, 1] (E_INVALIDARG otherwise, NaN included), and copies it into the red, green or blue table of the object, or all three (channels 1-4). A contrast of 1 is a step; from 0 up to 1 the ramp steepens about its middle, below 0 it flattens toward it; the brightness then adds `truncate(b * 255)` to each entry, clamped to 0-255. The original computes on the x87 at 53 bits: each value it keeps on the x87 stack is a double here and each dword it stores a float, and its tests show entries where 24-bit sums would give the next byte.
  - `pack_rgb` and `pack_argb` (0x001560C0, 0x00156050) multiply each channel by 255, round it (CVTSS2SI, ties to even) and pack it into a D3DCOLOR with no clamp: a channel out of 0-255 spills into the higher bytes, as the original's ORs leave it. They are thiscalls that never read ECX, bound as stdcall.
  - `get_material_colour` (0x00150D90, a vtable slot at 0x001E10BC that Ghidra never defined, `discovered_functions.csv`) reads record `index` of the material table at `*(0x00264D4C)` (D3DMATERIAL8's 0x44 bytes in records of 0x50) and writes one of its colours packed by its selector: 1 diffuse (ARGB), 2 specular, 4 ambient, 8 emissive (RGB), 0x10 the power, 0x20 all five (20 bytes), 0x100 the record's 0x44 bytes. Any other selector is E_INVALIDARG with nothing written; its footprint names the bytes the selector writes.

The rows are in `game/hybrid/src/rows/draw.cpp` (footprints from the templates, and `gamma_tables_written` and `material_colour_written` in `footprints_support.cpp`); the unit tests are `tests/game/test_draw_object.cpp`, `tests/game/test_gamma_ramp.cpp` and `tests/game/test_colour_pack.cpp`.

## In the game

Every-call A/B (`--ab-every 1`) of the area's rows over `new_game.txt`, `save_game.txt` and `load_game.txt` (120 virtual seconds each, spec M12 §1 criterion 4) found no difference, and the hash compare matched a pristine run with every row on. These 1 rows were never called through their own entries, and their unit tests check them. The volume transform is called only by the graffiti queries' C++ and the stage code the scripts do not reach.

| Row | Unit tests |
|---|---|
| `draw::transform_volume` | `tests/game/test_draw_object.cpp` |

Plan M18 T6.3 and T6.4: every-call A/B, in deterministic mode from the warm snapshot, found no difference over 60 virtual seconds of `fast_route213.txt` (through the heavy scene and into gameplay: `build_gamma_ramp` 10,806 comparisons, `get_material_colour` 200,187) and over the whole of `dogenzaka_stage.txt` (425 virtual seconds: `build_gamma_ramp` 76,589, `get_material_colour` 2,425,608). With every row on, the packers are called only from `get_material_colour`'s C++ on these routes, so their own entries were compared in runs with `get_material_colour` off (a `--replacements` file with `-draw::get_material_colour`), where the original 0x00150D90 calls them: `pack_rgb` 311,415 and `pack_argb` 200,190 comparisons over `fast_route213.txt`, 4,944,925 and 2,425,611 over `dogenzaka_stage.txt`, none different. In `integration_diff`'s garage run `math::clamp_float`, `draw::pack_rgb` and `draw::pack_argb` are no longer reached through their own entries (`kNotReached`).

## Not decompiled here

- 0x0004A6F0, the test of a point against a volume: the event batch decompiled it.
- The class's virtual methods (0x00047xxx-0x00048xxx) and its deleting destructor (0x0004A6C0): they call code that is not decompiled yet, or virtual methods.
