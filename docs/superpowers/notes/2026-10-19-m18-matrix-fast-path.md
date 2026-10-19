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
