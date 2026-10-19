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
| `fast_path.h` | The fast path's expressions and functions, templates on the unchecked vector type (spec M18-D8) |

The hybrid host binds each function to its original's convention, and gives each its A/B footprint, in `game/hybrid/src/replacements.cpp` and `footprints.cpp`. Unit tests are `tests/game/test_matrix_*.cpp`.

### The fast path (spec M18-D8)

The functions that compute rows (`translate`, `translate_by`, `translate_back_by`, `translate_x`/`_y`/`_z`,
`transform_point`, `transform_vector`, `transform_points`, `rotate_x`/`_y`/`_z` and so `rotate_xyz`, the 3x3 step of
`rotate_axis` and `rotate_quaternion`, `multiply_left` and `multiply_right`) compute with `Float4Unchecked`:
the hardware's IEEE arithmetic with no NaN rule after each operation. They test the lanes they store for NaN once,
and only a NaN computes the same expression again with `Float4`, whose SSE rule (M15-D13) then decides the NaN's bits.
Addition, subtraction and multiplication return NaN whenever an operand is NaN, so a result that is not NaN had no NaN
on its way and equals the per-operation result bit for bit; `game/include/game/float4.h` gives the argument and its
conditions (the recomputation reads the same inputs: nothing is stored in between, and a product row's coefficients
are read after the rows before it are stored, as the original reads them). Each expression is a template on the vector
type, written once for both paths. The functions themselves are templates on the unchecked type too, in `fast_path.h`;
`transform.cpp` and `rotate.cpp` run them with `Float4Unchecked`, and the tests also with a type whose NaNs are wrong
(below). They have internal linkage, as they had in the two files, so GCC still inlines them into their one caller
each: arm-vita-eabi-g++ 15 gives the same instructions as before on every path a number takes (only `multiply_right`
now finds the current matrix before it reads its argument, two reads with no store between).

The scales (`scale`, `scale_by`, `scale_uniform`, `scale_x`/`_y`/`_z`) stay on `Float4`: each lane is one MULPS, so
the per-operation path already tests each lane once and the fast path has no test to save. The PC timed it slower on
both backends, and nothing timed it on ARM.

On the Vita's VFP this removes the register transfer, compare and branch that followed every multiply and add (24 in a
point transform; now 3 or 4 a stored row) and keeps the rows in floating-point registers. GCC's ARMv7 SLP vectorizer is
turned off for `transform.cpp` and `rotate.cpp` (`game/CMakeLists.txt`), which would otherwise store each row through
the stack. `transform_points`' scalar branch (M16) was the first function done this way; it is now the same code as
the others. On the Vita that loop is M16's minus a stack round trip (80 to 69 instructions a point: the same loads,
arithmetic and NaN test, then four VSTRs to the output where M16 stored to the stack, reloaded and copied out); the
x86 scalar timing that came out slower reflects GCC packing the old lane loop with SSE, which ARM cannot do (the fast
path's note has the comparison). The [promotion note](../../../docs/superpowers/notes/2026-10-15-m16-matrix-batch-promotion.md) and
[optimization guide](../../../docs/optimizations.md) record that branch's ARM qualification and JSRF CPU measurements.

These are instruction counts, not a measured gain. The fast path is a candidate under spec M18-D8: it stays only if the
integrator's device A-B passes pass rule 3 on a whole-frame gain, and is reverted otherwise. The
[fast path's note](../../../docs/superpowers/notes/2026-10-19-m18-matrix-fast-path.md) has that run and the ceiling,
the changed functions' self time in the T6 profile.

`tests/game/test_matrix_fast_path.cpp` runs every one of these functions over matrices and inputs drawn from ordinary
floats and special values (NaNs of both signs with payloads, quiet and signalling, infinities whose sums and products
are invalid, signed zeros, denormals, values whose products underflow or overflow) and compares every stored bit with
the original's expression evaluated one operation at a time with `Float4` and with `Float4Scalar`. Those comparisons
alone catch a missing recomputation only where the hardware's NaNs differ from SSE's: on ARM (a positive default NaN
for invalid operations), and on the PC only where a compiler swapped a commutative operation's operands. So the same
file runs every function of `fast_path.h` with `Poisoned`, a `Float4Unchecked` whose arithmetic returns the NaN
0x7FDEAD00 (which neither SSE's rule nor any input gives) for every NaN result: a function that stored an unchecked NaN
instead of computing it again stores 0x7FDEAD00, and the test fails on every target. `tests/game/test_math_vector.cpp`
does the same for the math library's helpers with a `PoisonedFloat`. Negative control (Linux GCC, x86-64, 2026-10-19):
dropping any one of the twelve recomputations (`translate`, `translate_back`, `translate_along`, `transform_point`,
`transform_point4`, `transform_vector`, `turn`, `apply_3x3`, `store_product_row`, `store_product_row3`, and the math
library's `squared_length` and `scaled`) fails the poisoned tests every time; the older comparisons missed the dropped
`translate_along`. Batch regressions (aliasing and order) stay in `tests/game/test_matrix_batch.cpp`.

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
