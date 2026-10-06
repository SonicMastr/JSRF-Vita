# MMATRIX: the matrix stack

The game's matrix library, decompiled into portable C++ (spec `docs/superpowers/specs/2026-10-06-m9-portable-game-code-design.md` §4). In the XBE it is the section `MMATRIX` (0x001BA8A0-0x001BBAA2, 41 functions): hand-written SSE that keeps a stack of 4x4 float matrices, much like Sega's Ninja library.

| File | Functions |
|---|---|
| `matrix.h` | The layout (matrices, vectors, the stack's globals) and every declaration with its address and convention |
| `stack.cpp` | Identity, load, store, push, pop, the translation row, transpose, save and restore |
| `transform.cpp` | Translations, scales, and point, vector and batch transforms |
| `rotate.cpp` | Rotations about X, Y, Z, three angles, an axis and a quaternion; the two matrix products |
| `rows.h` | A matrix's rows as `Float4`s |

The hybrid host binds each function to its original's convention, and gives each its A/B footprint, in `game/hybrid/src/replacements.cpp` and `matrix_footprints.cpp`. Unit tests are `tests/game/test_matrix_*.cpp`.

## Not decompiled yet

| Address | Function | Why (spec M9 §4) |
|---|---|---|
| 0x001BAF70 | look-at | `rsqrtss` and `rcpss`: approximations whose results depend on the CPU (M9-D6 f) |
| 0x001BB460 | projection | `rcpss`, and an argument in XMM2 |
| 0x001BB690 | stack create | calls the allocator 0x00145A2F, not decompiled (M9-D4) |
| 0x001BB720 | stack destroy | calls the allocator's free 0x00145A5D |
| 0x001BB9C0 | - | calls the `fpatan` helpers 0x0014C770 and 0x0014C7D0 (M9-D6 f) |

## Checked in the game

`integration_diff` runs A/B over every real replacement for 60 virtual seconds of `tests/integration/inputs/new_game.txt` (title, attract demo, New Game into the GG's Garage), comparing each function's first call and every 64th after it, and a run with all of them must match a pristine run's hash log past frame 4000.

The functions below are never called in that run, so A/B cannot compare them there. They rely on their unit tests and on the lockstep comparison, and `integration_diff` lists them (`kNotReached` in `tests/integration/test_diff.cpp`):

| Function | Address | Call sites |
|---|---|---|
| `matrix::current_matrix` | 0x001BA9B0 | 0 (no direct call: an address taken elsewhere, or unused) |
| `matrix::reset_rotation` | 0x001BB3D0 | 2 |
| `matrix::set_translation` | 0x001BB430 | 2 |
| `matrix::translate_x` | 0x001BB630 | 14 |
| `matrix::scale` | 0x001BB230 | 22 |
| `matrix::scale_uniform` | 0x001BB2B0 | 4 |
| `matrix::scale_x` | 0x001BB960 | 2 |
| `matrix::scale_y` | 0x001BB980 | 2 |
| `matrix::scale_z` | 0x001BB9A0 | 3 |

Every other MMATRIX function was compared on every call in that run: 11,192,879 comparisons with no difference (`--ab-every 1`, 2026-10-06), from 3 calls of `matrix::save_stack` to 1,988,615 of `matrix::pop`.
