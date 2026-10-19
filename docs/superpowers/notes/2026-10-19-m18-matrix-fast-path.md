# The matrix fast path (M18 T6): its evidence, its keep rule and what it leaves (2026-10-19)

The change is spec M18-D8's amendment of 2026-10-19: the decompiled matrix library's functions that compute rows, and
the math library's sums of squares and normalizations, compute with `Float4Unchecked` (no SSE NaN rule after each
operation), test what they store for NaN once, and compute the same expression again with `Float4` only on a NaN
(`game/include/game/float4.h` gives the argument; `game/src/matrix/fast_path.h` and `game/src/math/vector_fast_path.h`
hold the functions; `game/src/matrix/README.md` the tests). The scales stay on `Float4`. This note records what shows
it exact, what decides whether it stays, and how big it can be. Numbers and addresses only; no capture or game data.

## Whether it stays: pass rule 3, on the devkit (not yet run)

A D8 port is kept only by pass rule 3, on a whole-frame gain (spec M18-D0, D8). Nothing here measured the fast path on
the device: the work was done on the PC, and the devkit is the integrator's. Until that run it is a candidate.

**The run** (spec M18-D0's method; `notes/2026-10-17-vita-devkit-measurement.md`):

- arms: base `b4a5cbab`, and the candidate: base with this branch's commits after the empty base commit `f7023868`
  cherry-picked onto it (`3aac668f` and every later one);
- reboot first; at least five pairs, interleaved A-B-A-B in one session; `--renderer gxm` with zero bank misses;
  Console Size;
- windows: every window of spec M18-D0 for rule 2 (no regression), and for rule 3 its target window, which the plan
  must name before the first device run. Proposed: garage free roam (garage_free_roam ticks 3600-4400), the goal window
  where the ceiling below is the largest share of the game thread (12.5%); the stage (dogenzaka_stage ticks
  24300-25300) has the largest ceiling in milliseconds. Each run's scene signature must match;
- measures and decision as rule 3 states them: fps with `--catch-up 1` (ticks per second with `--catch-up 3`), the
  paired differences favouring the candidate by the window's sign rule, a median paired difference of at least E (1%
  of base), and rule 2 in every window. Kept if all hold; otherwise every commit of it is reverted, and this note and
  the spec say so with the numbers.
- optionally, per function: `transform_points` (0x001BABA0) is the one function whose device-measured M16 loop was
  replaced; a sampled run of each arm can compare its share (the next section is why it should not be slower).

**How big it can be.** The ceiling is the self time of the functions it changes, in the T6 profile (run d,
`m18-port-plan.out/analysis/<window>.json`: each function's share of the game thread's samples times the census's
game-thread CPU a tick, `profile.md`, "The game thread by family"). Self time excludes callees; the bridges that call
these rows (`run_game_row`, `PortableAdapter`) are runtime, not counted, and unchanged.

| Window | Game thread a tick | Matrix library, all functions, self | The functions the fast path changes, self | Share of the game thread |
|---|---:|---:|---:|---:|
| heavy | 93.77 ms | 7.90 ms | 7.48 ms | 8.0% |
| garage talk | 20.77 ms | 2.31 ms | 2.21 ms | 10.6% |
| garage free roam | 25.37 ms | 3.31 ms | 3.16 ms | 12.5% |
| Dogenzaka stage | 63.95 ms | 6.22 ms | 5.56 ms | 8.7% |

"The functions the fast path changes": `transformed_point` and `combine` (the anonymous helpers the profile saw),
`translate`, `translate_by`, `translate_back_by`, `translate_x`/`_y`/`_z`, `transform_point`, `transform_vector`,
`transform_points`, the rotations (`rotate_x`/`_y`/`_z`, `rotate_xyz`, `rotate_axis`, `rotate_quaternion`), the two
products, and the math library's `squared_length`, `length_squared`, `length`, `distance`, `distance_squared` and the
three normalizations. The largest single entry is `transformed_point`: 3.28 ms heavy, 0.58 talk, 0.84 free roam, 3.08
stage. The scales (0.19 ms heavy, 0.16 stage) are not counted: they stay on `Float4`.

What it saves is some part of that ceiling, and nothing here measured how much. The static counts in the matrix
README (a point transform's ordinary path from about 230 instructions to 63-77 under arm-vita-eabi-g++ 15 -O3) are
instruction counts, not cycles; these functions wait on loads, stores and VFP latency, which a count does not see. The
estimate made before the review (the ceiling scaled by the instruction ratio) is withdrawn for that reason.

This replaces the figures given before the review ("7.1 ms heavy, 5.4 ms stage" for the library, "6.6 / 5.0 ms" for
the functions affected), which stated no definition; the table above sums every row of the analysis files by the
definitions given.

## `transform_points` on ARM: the M16 loop minus a stack round trip

M16's scalar branch of `transform_points` was measured on the device (`notes/2026-10-15-m16-matrix-batch-promotion.md`,
together with a collision-store change). The fast path replaced it with the generic `transform_point4<U>`, and on x86
the scalar backend timed slower (78 to 109 ns for 32 points), because GCC turned the M16 lane loop into packed SSE
there. ARMv7 GCC does not vectorize float arithmetic (NEON is not IEEE), so the x86 timing says nothing about the Vita.

The Vita's own code (arm-vita-eabi-g++ 15 -O3, each file with its build's flags: b4a5cbab's `transform.cpp` as its
stage B build compiled it, this branch's with `-fno-tree-slp-vectorize`), one point on the ordinary path:

| | b4a5cbab (M16 loop) | this branch |
|---|---:|---:|
| instructions | 80 | 69 |
| VFP loads (3 inputs, 16 matrix lanes; base also 2 reloads) | 21 | 19 |
| multiplies and adds (VMUL, VMLA, VADD) | 16 | 16 |
| VFP-to-core transfers for the NaN test | 4 | 4 |
| VFP stores | 5 | 4 |
| core loads and stores | 8 | 2 |

The loads of the point and the matrix, the arithmetic and the NaN test are the same instructions, scheduled and
register-allocated a little differently (VMLA on VFP rounds the product before the add: it is not fused). The M16 loop then wrote the four results to the
stack (one core store, three VSTRs), read them back as two 64-bit VLDRs from the bytes just stored, stored those to a
second stack slot, read that with an LDMIA and stored the four words to the output with four STRs (its `memcpy` of the
result); this branch stores the four lanes to the output with four VSTRs (the output is 16-byte aligned: the original
stores it with MOVAPS). So the new loop is the old one minus that round trip, two of whose loads read bytes stored just
before them. It is not expected to be slower; the optional per-function check above can confirm it.

## The save route: a host difference the build before has too

On `save_game.txt` (100 s, with the save test's unlock poke `*0x0022FCE0+0x7F34=0x80000001@4700`) jsrf-native differs
from the hybrid host at frame 5033 (tick 5299), in the heap, with every row and with `--replacements none`. It is not
this change's: b4a5cbab's own jsrf-native (win-x64-debug, built from b4a5cbab's tree) gives the same divergence at the
same frame against b4a5cbab's hybrid log, both with every row and with none, and its hash logs are equal frame for
frame to this branch's jsrf-native's (only the header's host-sha1 differs). With `--replacements none` no decompiled
code runs on either host, so the difference lies between the hosts and the translation. The hybrid logs of this branch
and of b4a5cbab are equal on the route when made back to back. The M18-D7 T5.1 record (on the bridge branch, spec
M18-D7) tracks the same frame-5033 heap difference (two heap dwords the hybrid host's stack switch leaves and
jsrf-native does not) under its open item on the save route, whose hash log also depends on when it runs.

## Follow-ups: exactness gaps the fast path leaves as they were

The review found these while checking the fast path. None is new here (each is in b4a5cbab's code) and none is fixed
by this change. The PC cannot show whether a route reaches them: plain float arithmetic on SSE hardware follows SSE's
rule but for swapped operands, and x86 loads any address, so the PC's hash logs match either way; only a device hash
compare could. Each is a defect against M15-D13 or M13-D6 on the Vita, waiting for its own task.

**Plain float arithmetic outside the NaN rule (M15-D13).** These compute with C++'s `+`, `-` and `*` on `float`, not
`sse_add`, `sse_subtract` and `sse_multiply`. On SSE hardware that is SSE's own rule but where the compiler swaps a
commutative operation's operands (which picks the other NaN when both are NaN). On the Vita, whose FPSCR has DN clear
(M15-D13), an invalid operation of numbers gives the positive default NaN 0x7FC00000 where SSE gives 0xFFC00000, and
two NaN operands give whichever the compiler put first:

- `matrix::rotate_axis` (0x001BAC70): the nine coefficient sums and differences `s_ij + c`, `s_ij - sy`, ...;
- `matrix::rotate_quaternion` (0x001BB7C0): every product, doubling (`twice`) and sum of the 3x3 part;
- `matrix::look_at` (0x001BAF70): the differences `target - eye` and `current - eye`, the squares and their sums, and
  the products with the reciprocal estimates;
- `math::add`, `scale`, `cross`, `subtract` (and their in-place forms), `add_scaled_in_place`, `lerp`,
  `horizontal_distance`, `horizontal_distance_squared` and `rotate_y`;
- `math::distance` and `distance_squared`: the three subtractions before the (fast-path) sum of squares.

The way to close them is this change's pattern: compute in plain arithmetic, test the stored values for NaN once, and
compute again with the `sse_*` helpers on a NaN, as templates on the arithmetic type so that the poisoned tests cover
them. Then give the tests their special values back: `test_matrix_fast_path.cpp`'s rotate_axis case draws only
ordinary axes and angles, and `test_math_vector.cpp`'s distance reference copies the functions' plain `v.x - w.x`.

**Scalar float loads of a caller's argument (M13-D6 alignment).** The original reads some arguments with MOVSS or
MOVUPS, which take any address; the C++ reads them as `float`, which ARMv7 compiles to VLDR, and VLDR faults on an
address that is not a multiple of 4. `multiply_right`'s matrix now goes through `row_any_alignment` (memcpy). Still
typed: `multiply_left`'s `left` coefficients (0x001BADB0 reads them with MOVSS), the point and vector transforms' `in`,
and the math functions' vector arguments except `lerp`'s, which already copies them (the M15 device note's packed
vector at 0x075D6C2A). A caller passing such a pointer would fault on the Vita as it would under b4a5cbab.

## Verification of the branch after the review (2026-10-19, at 5cb44741's code)

On the PC, from copies of a warm snapshot whose Z: cache is complete (`Media/Cache/JSRF_CACHE_COMPLETE*.CMP`
present; spec M4b-D8's hash logs need it):

- **Hash logs.** The hybrid host, `--recompiled all` with every replacement, equals b4a5cbab's on every frame line:
  new_game (3,597 frames), fast_route213 (4,196), garage_free_roam (9,591), dogenzaka_stage (25,475), and save_game
  (5,995) against b4a5cbab's run made beside it.
- **A/B** of 37 rows (the rows the fast path changes, the scales, and their decompiled callers): 30,414,325
  comparisons with no difference: every call on new_game (5,994,142), fast_route213 (9,026,338) and save_game
  (9,916,002); 1 in 8 on garage free roam (3,920,069); 1 in 64 on the stage (1,557,774). `multiply_right` has no
  caller through its row on any route; `look_at`, which calls it, was compared 47,955 times.
- **Native.** `integration_native`, `integration_recomp` and `integration_diff` pass. Windows jsrf-native equals the
  hybrid on fast_route213; the Linux jsrf-native built with the scalar `Float4` (the Vita's backend) and the PC's SSE
  estimate profile equals it on new_game, fast_route213, garage free roam and the stage. Save route: above.
- **Tests and builds.** Windows x86 and x64 debug, Linux GCC, Clang and scalar, and the Vita stage B SELF build with no
  warning; every unit test passes, the x86 suite twice in a row under the load of ten game runs (2,445 of 2,445: the
  one failure the first implementation round saw under load, never identified, did not recur). The portable check
  passes (its armv7-qemu and AArch64 steps skip in WSL); the armv7-qemu step, run in Docker as the README describes,
  passes 620 of 620 test cases on an emulated Cortex-A9.
