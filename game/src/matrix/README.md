# MMATRIX: the matrix stack

The game's matrix library, decompiled into portable C++ (spec `docs/superpowers/specs/2026-10-06-m9-portable-game-code-design.md` §4). In the XBE it is the section `MMATRIX` (0x001BA8A0-0x001BBAA2, 41 functions): hand-written SSE that keeps a stack of 4x4 float matrices, much like Sega's Ninja library.

| File | Functions |
|---|---|
| `matrix.h` | The layout (matrices, vectors, the stack's globals) and every declaration with its address and convention |
| `stack.cpp` | Identity, load, store, push, pop, the translation row, transpose, save and restore; creating and destroying the stack (spec M11) |
| `transform.cpp` | Translations, scales, and point, vector and batch transforms |
| `rotate.cpp` | Rotations about X, Y, Z, three angles, an axis and a quaternion; the two matrix products |
| `derived.cpp` | The look-at, the inverse and the Euler angles (spec M10) |
| `rows.h` | A matrix's rows as `Float4`s |

The hybrid host binds each function to its original's convention, and gives each its A/B footprint, in `game/hybrid/src/replacements.cpp` and `footprints.cpp`. Unit tests are `tests/game/test_matrix_*.cpp`.

On the Vita's scalar VFP backend, `transform_points` performs the original
multiply/add tree directly and checks the final four lanes for NaNs. A NaN
result is recomputed with the strict SSE-compatible helper before storing, so
payload priority and invalid-result bits are preserved (M15-D13). Matrix rows
remain live between points, and descriptor fields are captured before the loop
so overlapping output keeps the original order. The SSE and NEON paths retain
their existing vector implementation. Permanent batch regressions live in
`tests/game/test_matrix_batch.cpp`. Only the scalar `Float4` takes this branch (SSE
and NEON take the vector one), so `scripts/portable_check.sh` also builds and runs
the game tests with `-DJSRF_FLOAT4_SCALAR` (its `linux-gcc-scalar` pass); that pass
is what runs the file against the scalar tree. Actual ARM qualification and repeated JSRF
CPU measurements are recorded in the
[promotion note](../../../docs/superpowers/notes/2026-10-15-m16-matrix-batch-promotion.md)
and [optimization guide](../../../docs/optimizations.md).

## Decompiled later

M10 decompiled three functions M9 deferred, in `derived.cpp`: the look-at (0x001BAF70), the inverse (0x001BB460) and the Euler angles (0x001BB9C0), with the reciprocal estimates and the x87 seam (spec M10-D1, D2).

M11 decompiled the last two, once XAPI's virtual memory was portable: `matrix::create_stack` (0x001BB690) and `matrix::destroy_stack` (0x001BB720), in `stack.cpp`. They allocate and free the stack's block, so they are lockstep-only rows (spec M11-D3): the hash comparison checks them, not A/B.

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
| `matrix::multiply_right` | 0x001BAE90 | 1, in `matrix::look_at` (0x001BAF70): since M10 replaces the look-at, its C++ calls `multiply_right` directly, and A/B compares the look-at as a whole |

Every other MMATRIX function was compared on every call in that run: 11,192,879 comparisons with no difference (`--ab-every 1`, 2026-10-06), from 3 calls of `matrix::save_stack` to 1,988,615 of `matrix::pop`. M10's three were compared on every call too: 10,000 calls of `matrix::look_at`, 6,125 of `matrix::invert` and 23 of `matrix::matrix_angles`, with no difference.
